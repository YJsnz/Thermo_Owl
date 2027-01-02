#include "display_wire.h"
#include "tft_isotherms.h"
#include <string.h>

static void Put16(uint8_t *p, uint16_t n) { p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8); }
static void Put32(uint8_t *p, uint32_t n) { Put16(p, (uint16_t)n); Put16(p+2, (uint16_t)(n >> 16)); }
#ifndef OWL_WIRE_TX_ONLY
static uint16_t Get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t Get32(const uint8_t *p) { return Get16(p) | (uint32_t)Get16(p+2) << 16; }
#endif
static bool Newer(uint32_t a, uint32_t b) { return a != b && a - b <= INT32_MAX; }

uint16_t OwlWireCrc(const uint8_t *data, size_t n)
{
    uint16_t crc = 0xffff;
    while (n--) {
        crc ^= (uint16_t)*data++ << 8;
        for (unsigned i = 0; i < 8; ++i)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}

void OwlWirePack(uint8_t *body, const OwlField *f, uint16_t width_mm, uint16_t height_mm)
{
    body[0] = OWL_FIELD_COLS;
    body[1] = OWL_FIELD_ROWS;
    body[2] = 1; /* centi-Celsius */
    body[3] = 0;
    Put16(body+4, width_mm); Put16(body+6, height_mm);
    Put32(body+8, f->first_ms); Put32(body+12, f->last_ms);
    Put16(body+16, f->done); Put16(body+18, f->total);
    memcpy(body+OWL_WIRE_HEADER, f->valid, OWL_MASK_BYTES);
    for (int i = 0; i < OWL_FIELD_POINTS; ++i)
        Put16(body+OWL_WIRE_HEADER+OWL_MASK_BYTES+2*i,
              (uint16_t)f->centi_c[i/OWL_FIELD_COLS][i%OWL_FIELD_COLS]);
}

size_t OwlWireEncode(uint8_t *out, uint32_t session, uint32_t seq, uint8_t type,
                 uint32_t version, uint16_t offset, const uint8_t *data, unsigned count)
{
    if (!out || !session || !data || !count || count > OWL_WIRE_CHUNK) return 0;
    uint8_t raw[22+OWL_WIRE_CHUNK] = {1, type};
    Put32(raw+2, session); Put32(raw+6, seq); Put16(raw+10, 8+count);
    Put32(raw+12, version); Put16(raw+16, offset);
    Put16(raw+18, type == OWL_WIRE_FIELD ? OWL_WIRE_SIZE : 3);
    memcpy(raw+20, data, count);
    Put16(raw+20+count, OwlWireCrc(raw, 20+count));
    /* Short COBS frames never need a 254-byte run extension. */
    size_t code = 0, w = 1;
    for (size_t i = 0; i < 22+count; ++i) {
        if (raw[i]) out[w++] = raw[i];
        else { out[code] = (uint8_t)(w-code); code = w++; }
    }
    out[code] = (uint8_t)(w-code);
    out[w++] = 0;
    return w;
}

#ifndef OWL_WIRE_TX_ONLY
static bool Publish(OwlWireLink *l)
{
    const uint8_t *b = l->body, *mask = b+OWL_WIRE_HEADER;
    int16_t values[OWL_FIELD_POINTS];
    if (b[0] != OWL_FIELD_COLS || b[1] != OWL_FIELD_ROWS || b[2] != 1 || b[3] ||
        (mask[OWL_MASK_BYTES-1] & 0xf8)) return false;
    for (int i = 0; i < OWL_FIELD_POINTS; ++i) {
        int v = Get16(mask+OWL_MASK_BYTES+2*i);
        if (v >= 32768) v -= 65536;
        if ((mask[i/8] & (1u << (i%8))) && (v < -5000 || v > 15000)) return false;
        values[i] = (int16_t)v;
    }
    if (!OwlFieldSubmitMap(&l->inbox, values, OWL_FIELD_POINTS, mask, OWL_MASK_BYTES,
                           l->version, Get32(b+8), Get32(b+12), Get16(b+16),
                           Get16(b+18), Get16(b+4), Get16(b+6), NULL)) return false;
    l->inbox.pending.simulated = true; /* bench data only */
    l->has_view = false; /* require matching UI, never reuse a different version */
    return true;
}

static bool Packet(OwlWireLink *l, uint32_t now)
{
    uint8_t raw[OWL_WIRE_MAX];
    unsigned n = 0;
    for (unsigned i = 0; i < l->used;) {
        unsigned len = l->bytes[i++] - 1u;
        if (len > l->used - i) return false;
        memcpy(raw+n, l->bytes+i, len);
        n += len; i += len;
        if (i < l->used) raw[n++] = 0;
    }
    if (n <= 22 || n > 22+OWL_WIRE_CHUNK || raw[0] != 1 || Get16(raw+10) != n-14 ||
        Get32(raw+2) != l->session || OwlWireCrc(raw,n-2) != Get16(raw+n-2)) return false;
    uint32_t seq = Get32(raw+6), version = Get32(raw+12);
    if (l->seen && !Newer(seq,l->sequence)) return false;
    unsigned off = Get16(raw+16), total = Get16(raw+18), len = n-22;
    if (raw[1] == OWL_WIRE_UI) {
        if (off || total != 3 || len != 3 || !l->inbox.seen ||
            version != l->inbox.pending.version || raw[20] > 2 ||
            raw[21] > OWL_TFT_RISK || raw[22] > 1) return false;
        l->pending = (OwlWireView){raw[20],raw[21],raw[22]};
        l->has_view = true;
    } else {
        if (raw[1] != OWL_WIRE_FIELD || total != OWL_WIRE_SIZE || off > total || len > total-off ||
            (l->inbox.seen && !Newer(version,l->inbox.pending.version))) return false;
        if (!off) {
            if (l->assembling && !Newer(version,l->version)) return false;
            l->version = version; l->start = now; l->received = 0;
            l->assembling = true;
        }
        if (!l->assembling || version != l->version || off != l->received) return false;
        memcpy(l->body+off, raw+20, len);
        l->received += len;
        if (l->received == total) {
            l->assembling = false;
            if (!Publish(l)) return false;
            l->field_ms = now;
        }
    }
    l->sequence = seq;
    l->seen = true;
    return true;
}

void OwlWireReceive(OwlWireLink *l, uint32_t now, const uint8_t *bytes, size_t n)
{
    if (!l || !l->session || (!bytes && n)) return;
    if ((l->used || l->dropping) && now-l->packet_ms >= OWL_WIRE_TIMEOUT) {
        ++l->errors;
        l->used = 0;
        l->dropping = false;
    }
    if (n) l->packet_ms = now;
    if (l->assembling && now-l->start >= OWL_WIRE_TIMEOUT) {
        ++l->errors;
        l->assembling = false;
    }
    for (size_t i = 0; i < n; ++i) {
        if (!bytes[i]) {
            if (!l->dropping && l->used && !Packet(l,now)) ++l->errors;
            l->used = 0; l->dropping = false;
        } else if (!l->dropping) {
            if (l->used == OWL_WIRE_MAX-1) {
                l->dropping = true;
                ++l->errors;
            } else l->bytes[l->used++] = bytes[i];
        }
    }
}

bool OwlWireBeginFrame(OwlWireLink *l, OwlField *display)
{
    if (!l || !display || !l->has_view) return false;
    if (l->inbox.ready) {
        if (!OwlFieldTake(&l->inbox,display)) return false;
        l->active_ms = l->field_ms;
    }
    l->active = l->pending;
    l->has_view = false;
    return true;
}

#endif

static bool ValidView(OwlWireView v)
{
    return v.page <= 2 && v.layer <= OWL_TFT_RISK && v.fault <= 1;
}

bool OwlWireQueue(OwlWireTx *tx, const OwlField *f, uint16_t w, uint16_t h, OwlWireView v)
{
    if (!tx || !tx->session || !f || !w || !h || !ValidView(v) ||
        (tx->have_field && !Newer(f->version, tx->pending ? tx->pending_version : tx->version)))
        return false;
    if (tx->pending || (tx->queued && tx->offset)) {
        OwlWirePack(tx->body[tx->slot ^ 1u], f, w, h);
        tx->pending_version = f->version;
        tx->pending_view = v;
        tx->pending = true;
        return true;
    }
    OwlWirePack(tx->body[tx->slot], f, w, h);
    tx->version = f->version;
    tx->offset = 0;
    tx->view = v;
    tx->queued = tx->have_field = true;
    return true;
}

bool OwlWireSetView(OwlWireTx *tx, OwlWireView v)
{
    if (!tx || !tx->have_field || !ValidView(v)) return false;
    tx->view = v;
    if (tx->pending) tx->pending_view = v;
    tx->queued = true;
    return true;
}

size_t OwlWireWrite(OwlWireTx *tx, bool drained, bool priority_pending,
                    size_t (*write_bytes)(void *, const uint8_t *, size_t), void *ctx)
{
    if (!tx || !tx->session || !write_bytes) return 0;
    bool starting = tx->sent == tx->used;
    unsigned previous = tx->offset;
    if (starting) {
        if (!tx->queued || !drained || priority_pending) return 0;
        tx->sent = 0;
        if (tx->offset < OWL_WIRE_SIZE) {
            unsigned n = OWL_WIRE_SIZE - tx->offset;
            if (n > OWL_WIRE_CHUNK) n = OWL_WIRE_CHUNK;
            tx->used = OwlWireEncode(tx->packet, tx->session, ++tx->sequence, OWL_WIRE_FIELD,
                                     tx->version, tx->offset, tx->body[tx->slot] + tx->offset, n);
            tx->offset += n;
        } else {
            const uint8_t ui[] = {tx->view.page, tx->view.layer, tx->view.fault};
            tx->used = OwlWireEncode(tx->packet, tx->session, ++tx->sequence, OWL_WIRE_UI,
                                     tx->version, 0, ui, sizeof ui);
            tx->queued = false;
        }
    }
    size_t remaining = tx->used - tx->sent;
    size_t n = write_bytes(ctx, tx->packet + tx->sent, remaining);
    if (n > remaining) n = 0;
    if (!n && starting) {
        /* A full UART did not start this packet. Recheck priority next poll. */
        tx->offset = previous;
        tx->queued = true;
        tx->used = 0;
        --tx->sequence;
    }
    tx->sent += n;
    if (starting && n && !tx->queued && tx->pending) {
        /* The UI now owns its encoded bytes even on a short write. Promote
         * the waiting snapshot, but finish the immutable suffix first. */
        tx->slot ^= 1u;
        tx->version = tx->pending_version;
        tx->view = tx->pending_view;
        tx->offset = 0;
        tx->queued = true;
        tx->pending = false;
    }
    return n;
}

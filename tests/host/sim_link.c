#include "sim_link.h"
#include "tft_isotherms.h"
#include <string.h>

static void Put16(uint8_t *p, uint16_t n) { p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8); }
static void Put32(uint8_t *p, uint32_t n) { Put16(p, (uint16_t)n); Put16(p+2, (uint16_t)(n >> 16)); }
static uint16_t Get16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static uint32_t Get32(const uint8_t *p) { return Get16(p) | (uint32_t)Get16(p+2) << 16; }
static bool Newer(uint32_t a, uint32_t b) { return a != b && a - b <= INT32_MAX; }

uint16_t SimCrc(const uint8_t *data, size_t n)
{
    uint16_t crc = 0xffff;
    while (n--) {
        crc ^= (uint16_t)*data++ << 8;
        for (unsigned i = 0; i < 8; ++i)
            crc = (uint16_t)((crc << 1) ^ ((crc & 0x8000) ? 0x1021 : 0));
    }
    return crc;
}

void SimPack(uint8_t *body, const OwlField *f, uint16_t width_mm, uint16_t height_mm)
{
    body[0] = OWL_FIELD_COLS;
    body[1] = OWL_FIELD_ROWS;
    body[2] = 1; /* centi-Celsius */
    body[3] = 0;
    Put16(body+4, width_mm); Put16(body+6, height_mm);
    Put32(body+8, f->first_ms); Put32(body+12, f->last_ms);
    Put16(body+16, f->done); Put16(body+18, f->total);
    memcpy(body+SIM_HEADER, f->valid, OWL_MASK_BYTES);
    for (int i = 0; i < OWL_FIELD_POINTS; ++i)
        Put16(body+SIM_HEADER+OWL_MASK_BYTES+2*i,
              (uint16_t)f->centi_c[i/OWL_FIELD_COLS][i%OWL_FIELD_COLS]);
}

size_t SimEncode(uint8_t *out, uint32_t session, uint32_t seq, uint8_t type,
                 uint32_t version, uint16_t offset, const uint8_t *data, unsigned count)
{
    if (!data || !count || count > SIM_CHUNK) return 0;
    uint8_t raw[22+SIM_CHUNK] = {1, type};
    Put32(raw+2, session); Put32(raw+6, seq); Put16(raw+10, 8+count);
    Put32(raw+12, version); Put16(raw+16, offset);
    Put16(raw+18, type == SIM_FIELD ? SIM_SIZE : 3);
    memcpy(raw+20, data, count);
    Put16(raw+20+count, SimCrc(raw, 20+count));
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

static bool Publish(SimLink *l)
{
    const uint8_t *b = l->body, *mask = b+SIM_HEADER;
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
    l->inbox.pending.simulated = true;
    l->has_view = false; /* require matching UI, never reuse a different version */
    return true;
}

static bool Packet(SimLink *l, uint32_t now)
{
    uint8_t raw[SIM_WIRE];
    unsigned n = 0;
    for (unsigned i = 0; i < l->used;) {
        unsigned len = l->bytes[i++] - 1u;
        if (len > l->used - i) return false;
        memcpy(raw+n, l->bytes+i, len);
        n += len; i += len;
        if (i < l->used) raw[n++] = 0;
    }
    if (n <= 22 || n > 22+SIM_CHUNK || raw[0] != 1 || Get16(raw+10) != n-14 ||
        Get32(raw+2) != l->session || SimCrc(raw,n-2) != Get16(raw+n-2)) return false;
    uint32_t seq = Get32(raw+6), version = Get32(raw+12);
    if (l->seen && !Newer(seq,l->sequence)) return false;
    unsigned off = Get16(raw+16), total = Get16(raw+18), len = n-22;
    if (raw[1] == SIM_UI) {
        if (off || total != 3 || len != 3 || !l->inbox.seen ||
            version != l->inbox.pending.version || raw[20] > 2 ||
            raw[21] > OWL_TFT_RISK || raw[22] > 1) return false;
        l->pending = (SimView){raw[20],raw[21],raw[22]};
        l->has_view = true;
    } else {
        if (raw[1] != SIM_FIELD || total != SIM_SIZE || off > total || len > total-off ||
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
        }
    }
    l->sequence = seq;
    l->seen = true;
    return true;
}

void SimReceive(SimLink *l, uint32_t now, const uint8_t *bytes, size_t n)
{
    if (l->assembling && now-l->start >= SIM_TIMEOUT) {
        ++l->errors;
        l->assembling = false;
    }
    for (size_t i = 0; i < n; ++i) {
        if (!bytes[i]) {
            if (!l->dropping && l->used && !Packet(l,now)) ++l->errors;
            l->used = 0; l->dropping = false;
        } else if (!l->dropping) {
            if (l->used == SIM_WIRE-1) {
                l->dropping = true;
                ++l->errors;
            } else l->bytes[l->used++] = bytes[i];
        }
    }
}

bool SimBeginFrame(SimLink *l, OwlField *display)
{
    if (!l->has_view) return false;
    if (l->inbox.ready && !OwlFieldTake(&l->inbox,display)) return false;
    l->active = l->pending;
    l->has_view = false;
    return true;
}

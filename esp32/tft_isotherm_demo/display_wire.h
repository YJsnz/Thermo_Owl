#ifndef OWL_WIRE_LINK_H
#define OWL_WIRE_LINK_H
/* Experimental display-only profile shared with #35. No actuator commands. */
#include "field_grid.h"

enum { OWL_WIRE_MAX = 128, OWL_WIRE_CHUNK = 96, OWL_WIRE_HEADER = 20,
       OWL_WIRE_SIZE = OWL_WIRE_HEADER + OWL_MASK_BYTES + 2 * OWL_FIELD_POINTS,
       OWL_WIRE_TIMEOUT = 500, OWL_WIRE_STALE = 10000, OWL_WIRE_FIELD = 1, OWL_WIRE_UI = 2 };

typedef struct {
    uint8_t page, layer, fault;
} OwlWireView;

typedef struct {
    OwlFieldInbox inbox;
    OwlWireView pending, active;
    uint32_t session, sequence, version, start, errors, packet_ms, field_ms, active_ms;
    unsigned used, received;
    bool seen, assembling, dropping, has_view;
    uint8_t bytes[OWL_WIRE_MAX], body[OWL_WIRE_SIZE];
} OwlWireLink;

#ifdef __cplusplus
extern "C" {
#endif

/* One immutable encoded fragment at a time. A short write consumes only its prefix.
 * Caller checks UART drained + higher priority work before every new fragment. */
typedef struct {
    uint32_t session, sequence, version, pending_version;
    unsigned offset, used, sent;
    /* Preserve a started FIELD until its UI. Coalesce only the waiting slot. */
    uint8_t body[2][OWL_WIRE_SIZE], packet[OWL_WIRE_MAX], slot;
    OwlWireView view, pending_view;
    bool queued, have_field, pending;
} OwlWireTx;

bool OwlWireQueue(OwlWireTx *tx, const OwlField *f, uint16_t width_mm,
                  uint16_t height_mm, OwlWireView view);
bool OwlWireSetView(OwlWireTx *tx, OwlWireView view);
size_t OwlWireWrite(OwlWireTx *tx, bool drained, bool priority_pending,
                    size_t (*write_bytes)(void *, const uint8_t *, size_t), void *ctx);

uint16_t OwlWireCrc(const uint8_t *data, size_t n);
void OwlWirePack(uint8_t *body, const OwlField *f, uint16_t width_mm, uint16_t height_mm);
size_t OwlWireEncode(uint8_t *out, uint32_t session, uint32_t seq, uint8_t type,
                 uint32_t version, uint16_t offset, const uint8_t *data, unsigned count);
#ifndef OWL_WIRE_TX_ONLY
void OwlWireReceive(OwlWireLink *link, uint32_t now, const uint8_t *bytes, size_t n);
bool OwlWireBeginFrame(OwlWireLink *link, OwlField *display);
#endif
#ifdef __cplusplus
}
#endif
#endif

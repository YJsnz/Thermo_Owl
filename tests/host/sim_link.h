#ifndef SIM_LINK_H
#define SIM_LINK_H
/* Host fixture only. Field and UI message IDs are local to this simulator. */
#include "field_grid.h"

enum { SIM_WIRE = 128, SIM_CHUNK = 96, SIM_HEADER = 20,
       SIM_SIZE = SIM_HEADER + OWL_MASK_BYTES + 2 * OWL_FIELD_POINTS,
       SIM_TIMEOUT = 500, SIM_FIELD = 1, SIM_UI = 2 };

typedef struct {
    uint8_t page, layer, fault;
} SimView;

typedef struct {
    OwlFieldInbox inbox;
    SimView pending, active;
    uint32_t session, sequence, version, start, errors;
    unsigned used, received;
    bool seen, assembling, dropping, has_view;
    uint8_t bytes[SIM_WIRE], body[SIM_SIZE];
} SimLink;

uint16_t SimCrc(const uint8_t *data, size_t n);
void SimPack(uint8_t *body, const OwlField *f, uint16_t width_mm, uint16_t height_mm);
size_t SimEncode(uint8_t *out, uint32_t session, uint32_t seq, uint8_t type,
                 uint32_t version, uint16_t offset, const uint8_t *data, unsigned count);
void SimReceive(SimLink *link, uint32_t now, const uint8_t *bytes, size_t n);
bool SimBeginFrame(SimLink *link, OwlField *display);
#endif

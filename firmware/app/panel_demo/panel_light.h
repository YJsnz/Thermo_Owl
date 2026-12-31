#ifndef OWL_PANEL_LIGHT_H
#define OWL_PANEL_LIGHT_H
#include "panel.h"
#include "bh1750.h"

typedef struct {
    OwlBh1750 sensor;
    OwlCusum detector;
    uint32_t next_ms, missed;
} OwlPanelLight;

/* Board implementation is injected only in the optional dual sensor build. */
bool OwlPanelLightPlatform(OwlBh1750Hal *hal, uint8_t *addr7);
bool OwlPanelLightInit(OwlPanelLight *l, const OwlPanel *p, const OwlBh1750Hal *hal,
                       uint8_t addr, uint32_t first_ms);
bool OwlPanelLightPoll(OwlPanelLight *l, OwlPanel *p, uint32_t now);
#endif

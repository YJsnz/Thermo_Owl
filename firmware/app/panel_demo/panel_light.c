#include "panel_light.h"

#define LIGHT_PERIOD_MS 1000u

bool OwlPanelLightInit(OwlPanelLight *l, const OwlPanel *p, const OwlBh1750Hal *hal,
                       uint8_t addr, uint32_t first_ms)
{
    if (!l || !p || p->simulated) return false;
    uint32_t boot = p->handoff.detector.boot_id;
    *l = (OwlPanelLight){.next_ms = first_ms};
    /* Bench parameters in lux. Keep separate from the temperature baseline. */
    const OwlCusumConfig cfg = {{OWL_LIGHT,0,65535,820},8,3000,3000,5,0.5,5};
    return OwlBh1750Init(&l->sensor, hal, addr, OWL_BH1750_ONE_TIME_HIGH_RES, boot) == 0 &&
           OwlCusumInit(&l->detector, &cfg, boot);
}

bool OwlPanelLightPoll(OwlPanelLight *l, OwlPanel *p, uint32_t now)
{
    if (!l || !p || p->simulated || !l->detector.config.warmup ||
        l->sensor.boot_id != p->handoff.detector.boot_id) return false;
    OwlSample raw = {0};
    if (l->sensor.pending) {
        OwlBh1750Status st = OwlBh1750Read(&l->sensor, now, &raw, NULL);
        if (st == OWL_BH1750_NOT_READY) return false;
        if (st != OWL_BH1750_OK) raw.flags |= OWL_INVALID;
    } else {
        uint32_t late = now - l->next_ms;
        if (late > INT32_MAX) return false;
        l->missed = late / LIGHT_PERIOD_MS;
        l->next_ms += (l->missed + 1) * LIGHT_PERIOD_MS;
        if (OwlBh1750Start(&l->sensor, now, NULL) == OWL_BH1750_OK) return false;
        /* Start failure emits no driver sample. Do not invent a valid zero. */
        raw = (OwlSample){l->sensor.boot_id, l->sensor.seq++, now, OWL_LIGHT,
                          0, OWL_LUX, OWL_INVALID | OWL_IO_ERROR};
    }
    OwlPanelRecordLight(p, OwlSignalStep(&l->detector, raw, now), l->missed);
    return true;
}

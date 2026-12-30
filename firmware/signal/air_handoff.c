#include "air_handoff.h"

bool OwlAirInit(OwlAirHandoff *air, const OwlCusumConfig *config, uint32_t boot_id)
{
    if (!air) return false;
    *air = (OwlAirHandoff){0};
    return config && config->policy.kind == OWL_AIR_TEMP &&
           OwlCusumInit(&air->detector, config, boot_id);
}

static bool NewSlot(const OwlAirHandoff *air, uint32_t slot_ms)
{
    uint32_t dt = slot_ms - air->time_ms;
    return !air->has_slot || (dt && dt <= INT32_MAX);
}

bool OwlAirSettleMissing(OwlAirHandoff *air, uint32_t boot_id, uint32_t slot_ms,
                         uint32_t now_ms)
{
    if (!air || !air->detector.config.warmup || boot_id != air->detector.boot_id ||
        now_ms - slot_ms > INT32_MAX || !NewSlot(air, slot_ms)) return false;
    air->time_ms = slot_ms;
    air->has_slot = true;
    return true;
}

OwlAirResult OwlAirStep(OwlAirHandoff *air, OwlSample raw, uint32_t now_ms)
{
    OwlAirResult out = {.signal.sample = raw};
    if (!air || !air->detector.config.warmup) {
        out.signal.sample.flags |= OWL_INVALID | OWL_BAD_POLICY;
        return out;
    }

    /* Reject replays before CUSUM. Its own watermark tracks valid samples only. */
    uint32_t seq = raw.seq - air->seq;
    if (!NewSlot(air, raw.t_mono_ms) || (air->seen && (!seq || seq > INT32_MAX)))
        raw.flags |= OWL_STALE;
    out.signal = OwlSignalStep(&air->detector, raw, now_ms);
    const OwlSample *s = &out.signal.sample;
    if (s->flags & (OWL_STALE | OWL_BAD_TIME | OWL_BAD_KIND | OWL_OTHER_BOOT |
                    OWL_BAD_POLICY)) return out;

    air->has_slot = air->seen = true;
    air->seq = s->seq;
    air->time_ms = s->t_mono_ms;
    if (out.signal.accepted) {
        out.action = OWL_AIR_MEASURE;
        out.temp_c = s->value / 100.0;
    } else {
        out.action = OWL_AIR_MISSING;
    }
    return out;
}

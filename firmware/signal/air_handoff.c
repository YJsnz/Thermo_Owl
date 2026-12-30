#include "air_handoff.h"

bool OwlAirInit(OwlAirHandoff *air, const OwlCusumConfig *config, uint32_t boot_id)
{
    if (!air) return false;
    *air = (OwlAirHandoff){0};
    return config && config->policy.kind == OWL_AIR_TEMP &&
           OwlCusumInit(&air->detector, config, boot_id);
}

OwlAirResult OwlAirStep(OwlAirHandoff *air, OwlSample raw, uint32_t now_ms)
{
    OwlAirResult out = {.signal.sample = raw};
    if (!air || !air->detector.config.warmup) {
        out.signal.sample.flags |= OWL_INVALID | OWL_BAD_POLICY;
        return out;
    }

    /* Reject replays before CUSUM. Its own watermark tracks valid samples only. */
    uint32_t seq = raw.seq - air->seq, dt = raw.t_mono_ms - air->time_ms;
    if (air->seen && (!seq || seq > INT32_MAX || !dt || dt > INT32_MAX))
        raw.flags |= OWL_STALE;
    out.signal = OwlSignalStep(&air->detector, raw, now_ms);
    const OwlSample *s = &out.signal.sample;
    if (s->flags & (OWL_STALE | OWL_BAD_TIME | OWL_BAD_KIND | OWL_OTHER_BOOT |
                    OWL_BAD_POLICY)) return out;

    air->seen = true;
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

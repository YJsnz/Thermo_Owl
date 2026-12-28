#include "cusum.h"
#include <math.h>

bool OwlCusumInit(OwlCusum *s, const OwlCusumConfig *c, uint32_t boot_id)
{
    if (!s || !c || c->warmup < 2 || !c->max_gap_ms || c->max_gap_ms > INT32_MAX ||
        c->cooldown_ms > INT32_MAX || c->policy.max_age_ms > INT32_MAX ||
        c->policy.min_value > c->policy.max_value ||
        (unsigned)c->policy.kind > OWL_SURFACE_TEMP ||
        !isfinite(c->sigma_min) || c->sigma_min <= 0 ||
        !isfinite(c->k) || c->k < 0 || !isfinite(c->h) || c->h <= 0)
        return false;
    *s = (OwlCusum){.config = *c, .boot_id = boot_id};
    return true;
}

static void ResetBaseline(OwlCusum *s)
{
    s->count = 0;
    s->mean = s->m2 = s->sigma = s->up = s->down = 0;
    s->frozen = false;
}

OwlSignalResult OwlSignalStep(OwlCusum *s, OwlSample raw, uint32_t now_ms)
{
    OwlSignalResult out = {.sample = raw};
    if (!s || !s->config.warmup) {
        out.sample.flags |= OWL_INVALID | OWL_BAD_POLICY;
        return out;
    }
    const OwlCusumConfig *c = &s->config;
    out.sample = OwlValidate(raw, &c->policy, s->boot_id, now_ms);
    if (!OwlSampleUsable(&out.sample)) return out;

    uint32_t dt = raw.t_mono_ms - s->last_ms;
    uint32_t advance = raw.seq - s->last_seq;
    if (s->seen && (!advance || advance > INT32_MAX || !dt || dt > INT32_MAX)) {
        out.sample.flags |= OWL_STALE;
        return out;
    }
    out.accepted = true;
    bool gap = s->seen && dt > c->max_gap_ms;
    s->seen = true;
    s->last_seq = raw.seq;
    s->last_ms = raw.t_mono_ms;
    if (s->frozen && raw.t_mono_ms - s->alarm_ms < c->cooldown_ms) return out;
    if (s->frozen || gap) ResetBaseline(s);

    if (s->count < c->warmup) {
        /* Welford sample variance on a caller-selected stable interval. */
        double delta = raw.value - s->mean;
        s->mean += delta / ++s->count;
        s->m2 += delta * (raw.value - s->mean);
        if (s->count == c->warmup)
            s->sigma = fmax(c->sigma_min, sqrt(s->m2 / (s->count - 1)));
        return out;
    }
    double z = (raw.value - s->mean) / s->sigma;
    s->up = fmax(0, s->up + z - c->k);
    s->down = fmax(0, s->down - z - c->k);
    if (s->up > c->h || s->down > c->h) {
        out.change = s->up > c->h ? OWL_RISE : OWL_FALL;
        out.mean = s->mean;
        out.sigma = s->sigma;
        out.score = fmax(s->up, s->down);
        s->frozen = true;
        s->alarm_ms = raw.t_mono_ms;
    }
    return out;
}

#include "cusum.h"
#include <math.h>

static bool ValidConfig(const OwlCusumConfig *c)
{
    return c && c->warmup >= 2 && c->max_gap_ms && c->max_gap_ms <= INT32_MAX &&
           c->cooldown_ms <= INT32_MAX && c->policy.max_age_ms <= INT32_MAX &&
           c->policy.min_value <= c->policy.max_value &&
           (unsigned)c->policy.kind <= OWL_SURFACE_TEMP &&
           isfinite(c->sigma_min) && c->sigma_min >= 1.0 &&
           isfinite(c->k) && c->k >= 0 && isfinite(c->h) && c->h > 0;
}

bool OwlCusumInit(OwlCusum *s, const OwlCusumConfig *c, uint32_t boot_id)
{
    if (!s) return false;
    if (!ValidConfig(c)) {
        *s = (OwlCusum){0};
        return false;
    }
    *s = (OwlCusum){.config = *c, .boot_id = boot_id};
    return true;
}

static void ResetBaseline(OwlCusum *s)
{
    s->count = 0;
    s->mean = s->m2 = s->sigma = s->up = s->down = 0;
    s->frozen = false;
    s->alarm_ms = 0;
}

static bool ValidState(const OwlCusum *s)
{
    return s->count <= s->config.warmup &&
           isfinite(s->mean) && s->mean >= INT32_MIN && s->mean <= INT32_MAX &&
           isfinite(s->m2) && s->m2 >= 0 &&
           isfinite(s->sigma) && (s->count == s->config.warmup ?
               s->sigma >= s->config.sigma_min : s->sigma == 0) &&
           isfinite(s->up) && s->up >= 0 && isfinite(s->down) && s->down >= 0;
}

static OwlSignalResult NumericError(OwlCusum *s, OwlSample sample)
{
    /* Keep the sequence/time watermark so a replay cannot seed a new baseline. */
    ResetBaseline(s);
    sample.flags |= OWL_INVALID | OWL_NUMERIC_ERROR;
    return (OwlSignalResult){.sample = sample};
}

OwlSignalResult OwlSignalStep(OwlCusum *s, OwlSample raw, uint32_t now_ms)
{
    OwlSignalResult out = {.sample = raw};
    if (!s || !ValidConfig(&s->config)) {
        if (s) *s = (OwlCusum){0};
        out.sample.flags |= OWL_INVALID | OWL_BAD_POLICY;
        return out;
    }
    const OwlCusumConfig *c = &s->config;
    out.sample = OwlValidate(raw, &c->policy, s->boot_id, now_ms);
    if (!ValidState(s)) return NumericError(s, out.sample);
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
        if (!isfinite(s->mean) || !isfinite(s->m2) || s->m2 < 0)
            return NumericError(s, out.sample);
        if (s->count == c->warmup)
            s->sigma = fmax(c->sigma_min, sqrt(s->m2 / (s->count - 1)));
        return out;
    }
    double z = (raw.value - s->mean) / s->sigma;
    double up = s->up + z - c->k, down = s->down - z - c->k;
    /* Check before fmax: fmax(0, NaN) would silently mask a failure. */
    if (!isfinite(z) || !isfinite(up) || !isfinite(down))
        return NumericError(s, out.sample);
    s->up = fmax(0, up);
    s->down = fmax(0, down);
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

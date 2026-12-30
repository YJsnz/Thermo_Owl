#include <assert.h>
#include <stdio.h>
#include "air_handoff.h"
#include "kalman_temp.h"

static OwlAirHandoff air;
static OwlKalmanTemp filter;
static OwlKalmanStepResult step;

static OwlAirResult Feed(OwlSample s, uint32_t now, OwlAirAction expected)
{
    OwlAirResult r = OwlAirStep(&air, s, now);
    assert(r.action == expected && r.signal.sample.value == s.value);
    assert(r.signal.sample.seq == s.seq && r.signal.sample.t_mono_ms == s.t_mono_ms);
    assert((r.signal.sample.flags & s.flags) == s.flags);
    if (r.action == OWL_AIR_MEASURE) {
        assert(r.signal.accepted && OwlSampleUsable(&r.signal.sample));
        assert(!OwlKalmanTempUpdate(&filter, s.t_mono_ms, r.temp_c,
                                    r.signal.change != OWL_NO_CHANGE, &step));
        assert(step.raw_temp_c == s.value / 100.0);
    } else {
        assert(!r.signal.accepted && r.signal.change == OWL_NO_CHANGE);
        if (r.action == OWL_AIR_MISSING)
            assert(!OwlKalmanTempStepMissing(&filter, s.t_mono_ms));
    }
    return r;
}

static void CheckTimeout(const OwlCusumConfig *c, const OwlKalmanTempConfig *cfg)
{
    OwlSample s = {42, 1, 1000, OWL_AIR_TEMP, 2500, OWL_CENTI_C, 0};
    assert(!OwlAirSettleMissing(NULL, 42, 0, 0));
    assert(!OwlAirSettleMissing(&(OwlAirHandoff){0}, 42, 0, 0));
    assert(OwlAirInit(&air, c, 42) && !OwlKalmanTempInit(&filter, cfg));
    Feed(s, 1000, OWL_AIR_MEASURE);
    assert(!OwlAirSettleMissing(&air, 42, 1000, 2000));
    assert(!OwlAirSettleMissing(&air, 43, 4000, 4500));
    assert(!OwlAirSettleMissing(&air, 42, 4000, 3999));
    assert(OwlAirSettleMissing(&air, 42, 4000, 4500));
    assert(!OwlKalmanTempStepMissing(&filter, 4000));
    assert(!OwlAirSettleMissing(&air, 42, 4000, 5000));
    assert(!OwlAirSettleMissing(&air, 42, 3999, 5000));
    s.seq++; s.t_mono_ms = 4000; s.value = 2700;
    assert(Feed(s, 5000, OWL_AIR_SKIP).signal.sample.flags & OWL_STALE);
    assert(filter.missing_count == 1 && filter.last_ts_ms == 4000 && filter.temp_c == 25);
    assert(air.detector.count == 1 && air.seq == 1);
    s.t_mono_ms = 7000;
    Feed(s, 7000, OWL_AIR_MEASURE);
    assert(!filter.missing_count && filter.last_ts_ms == 7000);

    /* Timeout before the first message of the next boot, across clock wrap. */
    assert(OwlAirInit(&air, c, 43) && !OwlKalmanTempInit(&filter, cfg));
    assert(!OwlAirSettleMissing(&air, 42, 0, 0));
    assert(OwlAirSettleMissing(&air, 43, UINT32_MAX - 999, 0));
    assert(!OwlKalmanTempStepMissing(&filter, UINT32_MAX - 999));
    s.boot_id = 43; s.seq = 0; s.t_mono_ms = UINT32_MAX - 999;
    Feed(s, 0, OWL_AIR_SKIP);
    s.t_mono_ms = 2000;
    Feed(s, 2000, OWL_AIR_MEASURE);
    assert(step.reinitialized && air.seq == 0);
}

int main(void)
{
    OwlCusumConfig c = {{OWL_AIR_TEMP, -4000, 8000, 3000}, 2, 6000, 9000, 10, 0.5, 5};
    OwlKalmanTempConfig cfg;
    OwlKalmanTempConfigDefault(&cfg);
    cfg.require_cusum_for_q_boost = 0;
    cfg.max_missing = 3;
    assert(!OwlKalmanTempInit(&filter, &cfg));
    OwlSample s = {42, UINT32_MAX, UINT32_MAX - 999, OWL_AIR_TEMP, 0, OWL_CENTI_C, 0};
    assert(Feed(s, s.t_mono_ms, OWL_AIR_SKIP).signal.sample.flags & OWL_BAD_POLICY);
    assert(OwlAirInit(&air, &c, 42));
    Feed(s, s.t_mono_ms, OWL_AIR_MEASURE);
    assert(step.reinitialized && step.raw_temp_c == 0);
    s.seq++; s.t_mono_ms += 3000;
    Feed(s, s.t_mono_ms, OWL_AIR_MEASURE);
    s.seq++; s.t_mono_ms += 3000;
    s.value = -125;
    assert(Feed(s, s.t_mono_ms, OWL_AIR_MEASURE).signal.change == OWL_FALL);
    assert(step.q_boosted && step.raw_temp_c == -1.25);
    s.seq++; s.t_mono_ms += 3000;
    s.flags = OWL_SUSPECT;
    Feed(s, s.t_mono_ms, OWL_AIR_MEASURE);
    assert(air.detector.frozen);

    OwlSample other = s;
    other.seq++; other.t_mono_ms += 3000;
    other.kind = OWL_SURFACE_TEMP;
    Feed(other, other.t_mono_ms, OWL_AIR_SKIP);
    other.kind = OWL_AIR_TEMP;
    other.boot_id++;
    Feed(other, other.t_mono_ms, OWL_AIR_SKIP);
    other.boot_id--;
    Feed(other, other.t_mono_ms - 1, OWL_AIR_SKIP);
    Feed(other, other.t_mono_ms + 3001, OWL_AIR_SKIP);
    assert(filter.last_ts_ms == s.t_mono_ms && !filter.missing_count);

    s.value = 2500;
    for (unsigned i = 0; i < 3; ++i) {
        s.seq++; s.t_mono_ms += 3000;
        s.flags = i == 0 ? OWL_CHECKSUM : i == 1 ? OWL_TIMEOUT : 1u << 31;
        assert(Feed(s, s.t_mono_ms, OWL_AIR_MISSING).signal.sample.flags & OWL_INVALID);
        Feed(s, s.t_mono_ms, OWL_AIR_SKIP);
        s.flags = 0;
        assert(Feed(s, s.t_mono_ms, OWL_AIR_SKIP).signal.sample.flags & OWL_STALE);
        assert(filter.missing_count == i + 1);
    }
    assert(filter.disconnected);
    s.seq++; s.t_mono_ms += 3000;
    Feed(s, s.t_mono_ms, OWL_AIR_MEASURE);
    assert(step.reinitialized && step.est_temp_c == 25 && air.detector.count == 1);
    CheckTimeout(&c, &cfg);
    c.policy.kind = OWL_LIGHT;
    assert(!OwlAirInit(&air, &c, 42));
    Feed(s, s.t_mono_ms, OWL_AIR_SKIP);
    puts("Air -> CUSUM -> Kalman: wrap, drift, replay, 3 gaps and recovery OK");
}

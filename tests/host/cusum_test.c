#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include "cusum.h"

static OwlCusum s;
static OwlCusumConfig cfg = {{OWL_AIR_TEMP, -4000, 8000, 6000}, 8, 9000, 9000, 10, 0.5, 5};
static uint32_t seq, t;

static OwlSignalResult Feed(int value, uint32_t flags)
{
    t += 3000;
    OwlSample r = {7, seq++, t, OWL_AIR_TEMP, value, OWL_CENTI_C, flags};
    return OwlSignalStep(&s, r, t);
}

static void TestNumericLimits(void)
{
    OwlCusumConfig c = cfg;
    c.warmup = 2;
    const double invalid[] = {NAN, INFINITY, -INFINITY, 0, -1, DBL_MIN, 0.999};
    for (unsigned i = 0; i < sizeof invalid / sizeof invalid[0]; ++i) {
        c.sigma_min = invalid[i];
        assert(!OwlCusumInit(&s, &c, 7));
        OwlSignalResult r = Feed(0, 0);
        assert(!r.accepted && !r.change && r.score == 0);
        assert(r.sample.flags == (OWL_BAD_POLICY | OWL_INVALID));
    }
    c.sigma_min = 1;
    assert(OwlCusumInit(&s, &c, 7));
    Feed(0, 0);
    Feed(0, 0);
    OwlSignalResult r = Feed(8000, 0);
    assert(r.change == OWL_RISE && r.score == 7999.5 && isfinite(r.score));

    c.policy.min_value = INT32_MIN;
    c.policy.max_value = INT32_MAX;
    assert(OwlCusumInit(&s, &c, 7));
    Feed(INT32_MAX, 0);
    Feed(INT32_MAX, 0);
    r = Feed(INT32_MIN, 0);
    assert(r.change == OWL_FALL && isfinite(r.score) && r.score == 4294967294.5);

    /* Faults must be caught before cooldown, division or fmax can hide them. */
    for (unsigned i = 0; i < 6; ++i) {
        assert(OwlCusumInit(&s, &c, 7));
        Feed(0, 0);
        if (i != 0) Feed(0, 0);
        switch (i) {
        case 0: s.m2 = NAN; break;
        case 1: s.mean = INFINITY; break;
        case 2: s.sigma = DBL_MIN; break;
        case 3: s.up = INFINITY; break;
        case 4: s.down = NAN; break;
        case 5: Feed(8000, 0); assert(s.frozen); s.sigma = NAN; break;
        }
        r = Feed(123, OWL_SUSPECT);
        assert(!r.accepted && !r.change && r.mean == 0 && r.sigma == 0 && r.score == 0);
        assert(r.sample.flags == (OWL_INVALID | OWL_NUMERIC_ERROR | OWL_SUSPECT));
        assert(r.sample.value == 123 && !OwlSampleUsable(&r.sample));
        assert(!s.frozen && !s.count && s.seen && s.up == 0 && s.down == 0);
        assert(Feed(0, 0).accepted && s.count == 1);
        assert(Feed(0, 0).accepted && s.sigma == 1);
        assert(Feed(8000, 0).change == OWL_RISE);
    }
    s.config.k = NAN;
    r = Feed(0, 0);
    assert(!r.accepted && (r.sample.flags & OWL_BAD_POLICY) && !s.config.warmup);
}

int main(void)
{
    TestNumericLimits();
    assert(OwlCusumInit(&s, &cfg, 7));
    OwlSignalResult unknown = Feed(2500, UINT32_C(1) << 31);
    assert(!unknown.accepted && !unknown.change && !s.seen && !s.count);
    assert(unknown.sample.flags == (OWL_INVALID | (UINT32_C(1) << 31)));
    t = UINT32_MAX - 15000;
    seq = UINT32_MAX - 4;
    for (int i = 0; i < 1200; ++i) {
        OwlSignalResult a = Feed(2500 + (i % 2 ? 5 : -5), 0);
        assert(a.accepted && !a.change);
    }
    assert(s.mean == 2500 && s.sigma == 10);
    assert(!Feed(7000, OWL_CHECKSUM).accepted);
    assert(!Feed(0, OWL_STALE).accepted);
    assert(s.up == 0 && s.down == 0);
    for (int i = 0; i < 10; ++i) assert(!Feed(2510, 0).change);
    assert(s.up == cfg.h);
    OwlSample dup = {7, seq-1, t, OWL_AIR_TEMP, 2510, OWL_CENTI_C, 0};
    assert(OwlSignalStep(&s, dup, t).sample.flags == OWL_STALE);
    dup.seq -= 2;
    assert(!OwlSignalStep(&s, dup, t).accepted);
    dup.boot_id = 6;
    assert(!OwlSignalStep(&s, dup, t).accepted);
    OwlSignalResult up = Feed(2510, 0);
    assert(up.change == OWL_RISE && up.score == 5.5 && up.sample.value == 2510);
    assert(Feed(2520, 0).accepted && s.frozen && s.mean == 2500);
    assert(!Feed(2520, 0).change && s.frozen);
    for (int i = 0; i < 8; ++i) assert(!Feed(2520, 0).change);
    assert(!s.frozen && s.mean == 2520);
    assert(!Feed(2490, 0).change);
    assert(!Feed(2490, 0).change);
    OwlSignalResult down = Feed(2490, 0);
    assert(down.change == OWL_FALL && down.score == 7.5 && down.sigma == 10);
    t += 12000;
    assert(!Feed(0, 0).change && s.count == 1);
    for (int i = 1; i < 8; ++i) Feed(i % 2 ? 100 : 0, 0);
    assert(s.sigma > 53 && s.sigma < 54);
    Feed(170, 0);
    t += 9001;
    assert(!Feed(5000, 0).change && s.count == 1 && s.up == 0);
    assert(!OwlSignalStep(NULL, dup, t).accepted);
    puts("simulation: 1200 stable samples, 0 alarms; rise #11 (+30s), fall #3 (+6s)");
}

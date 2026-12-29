#include <assert.h>
#include <stddef.h>
#include "validate.h"

static void TestQualityMapping(void)
{
    OwlSamplePolicy p = {OWL_AIR_TEMP, -4000, 8000, 10};
    OwlSample r = {1, 1, 0, OWL_AIR_TEMP, 0, OWL_CENTI_C, 0};
    /* All combinations of the 15 defined bits, including bare driver errors. */
    for (uint32_t f = 0; f < (UINT32_C(1) << 15); ++f) {
        r.flags = f;
        OwlSample s = OwlValidate(r, &p, 1, 5);
        bool bad = (f & ~(uint32_t)(OWL_SUSPECT | OWL_STALE)) != 0;
        uint32_t expected = (bad ? 1u : 0u) | ((f & OWL_STALE) ? 2u : 0u);
        assert(s.flags == (f | (bad ? OWL_INVALID : 0u)));
        assert(OwlSampleUsable(&r) == (expected == 0));
        assert(OwlSampleUsable(&s) == (expected == 0));
        assert(OwlEnvV1Flags(f) == expected && OwlEnvV1Flags(s.flags) == expected);
    }
    for (unsigned bit = 15; bit < 32; ++bit) {
        r.flags = UINT32_C(1) << bit;
        assert(!OwlSampleUsable(&r) && OwlEnvV1Flags(r.flags) == 1);
        OwlSample s = OwlValidate(r, &p, 1, 5);
        assert(!OwlSampleUsable(&s) && s.flags == (r.flags | OWL_INVALID));
        r.flags |= OWL_SUSPECT;
        s = OwlValidate(r, &p, 1, 11);
        assert(s.flags == (r.flags | OWL_INVALID | OWL_STALE));
        assert(OwlEnvV1Flags(s.flags) == 3 && s.value == r.value);
    }
    assert(OwlEnvV1Flags(UINT32_MAX) == 3);
}

int main(void)
{
    TestQualityMapping();
    OwlSamplePolicy p = {OWL_AIR_TEMP, -4000, 8000, 10};
    OwlSample r = {1, 42, UINT32_MAX - 4, OWL_AIR_TEMP, 0, OWL_CENTI_C, 0};
    OwlSample s = OwlValidate(r, &p, 1, 5);
    assert(OwlSampleUsable(&s) && s.value == 0 && s.seq == 42);
    assert(OwlValidate(r, &p, 1, 6).flags == OWL_STALE);
    assert(OwlValidate(r, &p, 1, r.t_mono_ms - 1).flags == (OWL_INVALID | OWL_BAD_TIME));
    assert(OwlValidate(r, &p, 2, 5).flags == (OWL_INVALID | OWL_STALE | OWL_OTHER_BOOT));
    r.value = -4000;
    r.flags = OWL_SUSPECT;
    s = OwlValidate(r, &p, 1, 0);
    assert(OwlSampleUsable(&s) && s.flags == OWL_SUSPECT);
    r.flags = OWL_CHECKSUM | OWL_TIMEOUT;
    r.value = 8001;
    s = OwlValidate(r, &p, 1, 8);
    assert(s.flags == (r.flags | OWL_STALE | OWL_INVALID | OWL_OUT_OF_RANGE));
    assert(!OwlSampleUsable(&s) && s.value == 8001 && r.flags == (OWL_CHECKSUM | OWL_TIMEOUT));
    assert(OwlValidate(r, NULL, 1, 5).flags & OWL_BAD_POLICY);
    p.max_age_ms = UINT32_MAX;
    assert(OwlValidate(r, &p, 1, 5).flags & OWL_BAD_POLICY);
    p = (OwlSamplePolicy){OWL_HUMIDITY, -1, 1000, 100};
    r = (OwlSample){1, 1, 1, OWL_HUMIDITY, 101, OWL_PERCENT_RH, 0};
    assert(OwlValidate(r, &p, 1, 2).flags == (OWL_INVALID | OWL_OUT_OF_RANGE));
    r.value = 100;
    assert(!OwlValidate(r, &p, 1, 2).flags);
    r.kind = OWL_LIGHT;
    assert(OwlValidate(r, &p, 1, 2).flags == (OWL_INVALID | OWL_BAD_KIND | OWL_BAD_UNIT));
    p.kind = OWL_LIGHT;
    r.unit = OWL_LUX;
    r.flags = OWL_OCCLUDED | OWL_SATURATED | OWL_IO_ERROR;
    assert(OwlValidate(r, &p, 1, 2).flags == (OWL_INVALID | r.flags));
    assert(!OwlSampleUsable(NULL));
}

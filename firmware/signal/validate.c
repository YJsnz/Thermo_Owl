#include "validate.h"

OwlSample OwlValidate(OwlSample raw, const OwlSamplePolicy *policy,
                      uint32_t boot_id, uint32_t now_ms)
{
    switch (raw.kind) {
    case OWL_AIR_TEMP:
    case OWL_SURFACE_TEMP:
        if (raw.unit != OWL_CENTI_C) raw.flags |= OWL_BAD_UNIT;
        break;
    case OWL_HUMIDITY:
        if (raw.unit != OWL_PERCENT_RH) raw.flags |= OWL_BAD_UNIT;
        if (raw.value < 0 || raw.value > 100) raw.flags |= OWL_OUT_OF_RANGE;
        break;
    case OWL_LIGHT:
        if (raw.unit != OWL_LUX) raw.flags |= OWL_BAD_UNIT;
        if (raw.value < 0) raw.flags |= OWL_OUT_OF_RANGE;
        break;
    default:
        raw.flags |= OWL_BAD_KIND;
    }
    if (!policy || policy->min_value > policy->max_value || policy->max_age_ms > INT32_MAX) {
        raw.flags |= OWL_BAD_POLICY;
    } else {
        if (raw.kind != policy->kind) raw.flags |= OWL_BAD_KIND;
        if (raw.value < policy->min_value || raw.value > policy->max_value)
            raw.flags |= OWL_OUT_OF_RANGE;
        if (raw.boot_id != boot_id) {
            raw.flags |= OWL_OTHER_BOOT | OWL_STALE;
        } else {
            uint32_t age = now_ms - raw.t_mono_ms;
            if (age > INT32_MAX) raw.flags |= OWL_BAD_TIME;
            else if (age > policy->max_age_ms) raw.flags |= OWL_STALE;
        }
    }
    if (OwlQualityInvalid(raw.flags)) raw.flags |= OWL_INVALID;
    return raw;
}

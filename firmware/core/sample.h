#ifndef OWL_SAMPLE_H
#define OWL_SAMPLE_H

#include <stdbool.h>
#include <stdint.h>
#include "quality.h"

typedef enum {
    OWL_AIR_TEMP, OWL_HUMIDITY, OWL_LIGHT, OWL_SURFACE_TEMP
} OwlKind;

typedef enum { OWL_CENTI_C, OWL_PERCENT_RH, OWL_LUX } OwlUnit;

/* Raw measurements only. Never replace value with a prediction or estimate. */
typedef struct {
    uint32_t boot_id, seq, t_mono_ms;
    OwlKind kind;
    int32_t value;
    OwlUnit unit;
    uint32_t flags;
} OwlSample;

static inline bool OwlSampleUsable(const OwlSample *s)
{
    return s && !OwlQualityInvalid(s->flags) && !(s->flags & OWL_STALE);
}
#endif

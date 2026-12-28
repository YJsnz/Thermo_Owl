#ifndef OWL_VALIDATE_H
#define OWL_VALIDATE_H

#include "sample.h"

typedef struct {
    OwlKind kind;
    int32_t min_value, max_value; /* inclusive, in the channel's raw unit */
    uint32_t max_age_ms;          /* inclusive, less than half a tick cycle */
} OwlSamplePolicy;

OwlSample OwlValidate(OwlSample raw, const OwlSamplePolicy *policy,
                      uint32_t boot_id, uint32_t now_ms);
#endif

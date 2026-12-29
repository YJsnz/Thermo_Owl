#ifndef OWL_CUSUM_H
#define OWL_CUSUM_H

#include "validate.h"

typedef struct {
    OwlSamplePolicy policy;
    uint32_t warmup, cooldown_ms, max_gap_ms;
    double sigma_min; /* At least one raw integer count. Use the device resolution. */
    double k, h;
} OwlCusumConfig;

typedef enum { OWL_FALL = -1, OWL_NO_CHANGE = 0, OWL_RISE = 1 } OwlChange;

typedef struct {
    OwlSample sample;
    OwlChange change;
    double mean, sigma, score;
    bool accepted; /* new, usable raw measurement, including during cooldown */
} OwlSignalResult;

typedef struct {
    OwlCusumConfig config;
    uint32_t boot_id, last_seq, last_ms, alarm_ms, count;
    bool seen, frozen;
    double mean, m2, sigma, up, down;
} OwlCusum;

/* One detector per channel. Reinitialize on each boot. */
bool OwlCusumInit(OwlCusum *state, const OwlCusumConfig *config, uint32_t boot_id);
OwlSignalResult OwlSignalStep(OwlCusum *state, OwlSample raw, uint32_t now_ms);
#endif

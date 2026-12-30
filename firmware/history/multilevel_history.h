#ifndef OWL_MULTILEVEL_HISTORY_H
#define OWL_MULTILEVEL_HISTORY_H

#include <stdint.h>
#include "temperature_history.h"

#define OWL_MULTI_HISTORY_CAPACITY 120u
#define OWL_MULTI_HISTORY_LEVELS   4u

#define OWL_HIST_SPAN_L0_S 3u
#define OWL_HIST_SPAN_L1_S 15u
#define OWL_HIST_SPAN_L2_S 60u
#define OWL_HIST_SPAN_L3_S 720u

typedef enum {
    OWL_HIST_L0 = 0,
    OWL_HIST_L1 = 1,
    OWL_HIST_L2 = 2,
    OWL_HIST_L3 = 3,
} OwlHistoryLevel;

typedef enum {
    OWL_MULTI_HIST_OK = 0,
    OWL_MULTI_HIST_ERR_INVALID_ARG = -1,
    OWL_MULTI_HIST_ERR_NON_MONOTONIC = -2,
    OWL_MULTI_HIST_ERR_DUPLICATE_TIME = -3,
} OwlMultiHistoryStatus;

/*
 * Time-boundary M4 summary bucket.
 * Preserves original sample timestamps for first, last, minimum, and maximum.
 * Legal 0.00 C (centi_celsius == 0, valid == 1) and negative values are kept.
 * Invalid samples and skipped slots set has_gap = 1 without polluting values.
 */
typedef struct {
    uint32_t bucket_start_s;
    uint32_t span_s;
    OwlTemperatureSample first;
    OwlTemperatureSample last;
    OwlTemperatureSample minimum;
    OwlTemperatureSample maximum;
    uint8_t has_value;
    uint8_t has_gap;
    uint16_t valid_count;
    uint16_t sample_count;
} OwlM4SummaryBucket;

/*
 * Each level holds up to OWL_MULTI_HISTORY_CAPACITY (120) finalized buckets
 * plus 1 currently active bucket (up to 121 buckets visible via Count/At/QueryWindow).
 */
typedef struct {
    OwlM4SummaryBucket ring[OWL_MULTI_HISTORY_CAPACITY];
    uint16_t head;
    uint16_t count;
    OwlM4SummaryBucket active;
    uint8_t has_active;
    uint32_t active_index;
    uint32_t active_last_s;
    uint32_t span_s;
} OwlHistoryRing;

/*
 * Note: sizeof(OwlMultiHistory) is ~23 KB on typical 32-bit ABIs.
 * On MCUs, allocate statically or in controlled heap rather than on a small task stack.
 */
typedef struct {
    OwlHistoryRing levels[OWL_MULTI_HISTORY_LEVELS];
    uint32_t last_seconds;
    uint8_t has_last;
} OwlMultiHistory;

#ifdef __cplusplus
extern "C" {
#endif

void OwlMultiHistoryInit(OwlMultiHistory *history);

OwlMultiHistoryStatus OwlMultiHistoryPush(OwlMultiHistory *history,
                                          OwlTemperatureSample sample);

/* Returns number of buckets available at level (finalized + active if present). */
uint32_t OwlMultiHistoryCount(const OwlMultiHistory *history, OwlHistoryLevel level);

/*
 * Reads bucket at chronological index (0 = oldest, count-1 = newest,
 * including the currently open active bucket).
 * Returns pointer to internal bucket, or NULL on invalid args / out of range.
 */
const OwlM4SummaryBucket *OwlMultiHistoryAt(const OwlMultiHistory *history,
                                            OwlHistoryLevel level,
                                            uint32_t index);

/*
 * Copies chronological buckets overlapping [start_s, start_s + duration_s)
 * into out_buckets (up to max_out).
 */
OwlMultiHistoryStatus OwlMultiHistoryQueryWindow(const OwlMultiHistory *history,
                                                 OwlHistoryLevel level,
                                                 uint32_t start_s,
                                                 uint32_t duration_s,
                                                 OwlM4SummaryBucket *out_buckets,
                                                 uint32_t max_out,
                                                 uint32_t *out_count);

#ifdef __cplusplus
}
#endif

#endif

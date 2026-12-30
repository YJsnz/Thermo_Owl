#include "multilevel_history.h"
#include <string.h>

static const uint32_t kLevelSpans[OWL_MULTI_HISTORY_LEVELS] = {
    OWL_HIST_SPAN_L0_S,
    OWL_HIST_SPAN_L1_S,
    OWL_HIST_SPAN_L2_S,
    OWL_HIST_SPAN_L3_S,
};

static int level_valid(OwlHistoryLevel level)
{
    return (unsigned int)level < OWL_MULTI_HISTORY_LEVELS;
}

static void ring_push_finalized(OwlHistoryRing *ring, const OwlM4SummaryBucket *bucket)
{
    ring->ring[ring->head] = *bucket;
    ring->head = (uint16_t)((ring->head + 1u) % OWL_MULTI_HISTORY_CAPACITY);
    if (ring->count < OWL_MULTI_HISTORY_CAPACITY) {
        ring->count++;
    }
}

static void bucket_init(OwlM4SummaryBucket *bucket, uint32_t bucket_index, uint32_t span_s)
{
    memset(bucket, 0, sizeof(*bucket));
    bucket->bucket_start_s = bucket_index * span_s;
    bucket->span_s = span_s;
}

static void bucket_add_sample(OwlM4SummaryBucket *bucket, OwlTemperatureSample sample)
{
    if (bucket->sample_count < 0xFFFFu) {
        bucket->sample_count++;
    }
    if (!sample.valid) {
        bucket->has_gap = 1u;
        return;
    }
    if (bucket->valid_count < 0xFFFFu) {
        bucket->valid_count++;
    }
    if (!bucket->has_value) {
        bucket->first = sample;
        bucket->last = sample;
        bucket->minimum = sample;
        bucket->maximum = sample;
        bucket->has_value = 1u;
        return;
    }
    bucket->last = sample;
    if (sample.centi_celsius < bucket->minimum.centi_celsius) {
        bucket->minimum = sample;
    }
    if (sample.centi_celsius > bucket->maximum.centi_celsius) {
        bucket->maximum = sample;
    }
}

static void push_gap_range(OwlHistoryRing *ring, uint32_t start_index, uint32_t end_index)
{
    if (end_index <= start_index) {
        return;
    }
    uint32_t gap_count = end_index - start_index;
    uint32_t first_idx = start_index;
    if (gap_count > OWL_MULTI_HISTORY_CAPACITY) {
        first_idx = end_index - OWL_MULTI_HISTORY_CAPACITY;
    }
    for (uint32_t idx = first_idx; idx < end_index; ++idx) {
        OwlM4SummaryBucket gap_bucket;
        bucket_init(&gap_bucket, idx, ring->span_s);
        gap_bucket.has_gap = 1u;
        ring_push_finalized(ring, &gap_bucket);
    }
}

static void level_push_sample(OwlHistoryRing *ring,
                              OwlTemperatureSample sample,
                              int has_prev,
                              uint32_t prev_s)
{
    uint32_t idx = sample.seconds / ring->span_s;

    if (!ring->has_active) {
        bucket_init(&ring->active, idx, ring->span_s);
        ring->active_index = idx;
        ring->has_active = 1u;
        if ((sample.seconds - ring->active.bucket_start_s) >= OWL_HIST_SPAN_L0_S) {
            ring->active.has_gap = 1u;
        }
    } else if (idx > ring->active_index) {
        uint32_t bucket_end_s = (UINT32_MAX - ring->active.bucket_start_s < ring->span_s)
                                    ? UINT32_MAX
                                    : (ring->active.bucket_start_s + ring->span_s);
        if (!ring->active.has_value || (bucket_end_s - ring->active_last_s) > OWL_HIST_SPAN_L0_S) {
            ring->active.has_gap = 1u;
        }
        ring_push_finalized(ring, &ring->active);
        if (idx > ring->active_index + 1u) {
            push_gap_range(ring, ring->active_index + 1u, idx);
        }

        bucket_init(&ring->active, idx, ring->span_s);
        ring->active_index = idx;
        if ((sample.seconds - ring->active.bucket_start_s) >= OWL_HIST_SPAN_L0_S ||
            (has_prev && (sample.seconds - prev_s) > OWL_HIST_SPAN_L0_S)) {
            ring->active.has_gap = 1u;
        }
    } else if (has_prev && (sample.seconds - prev_s) > OWL_HIST_SPAN_L0_S) {
        ring->active.has_gap = 1u;
    }

    bucket_add_sample(&ring->active, sample);
    ring->active_last_s = sample.seconds;
}

void OwlMultiHistoryInit(OwlMultiHistory *history)
{
    if (!history) {
        return;
    }
    memset(history, 0, sizeof(*history));
    for (unsigned int i = 0; i < OWL_MULTI_HISTORY_LEVELS; ++i) {
        history->levels[i].span_s = kLevelSpans[i];
    }
}

OwlMultiHistoryStatus OwlMultiHistoryPush(OwlMultiHistory *history,
                                          OwlTemperatureSample sample)
{
    if (!history) {
        return OWL_MULTI_HIST_ERR_INVALID_ARG;
    }
    if (history->has_last) {
        if (sample.seconds < history->last_seconds) {
            return OWL_MULTI_HIST_ERR_NON_MONOTONIC;
        }
        if (sample.seconds == history->last_seconds) {
            return OWL_MULTI_HIST_ERR_DUPLICATE_TIME;
        }
    }

    int has_prev = history->has_last ? 1 : 0;
    uint32_t prev_s = history->last_seconds;
    for (unsigned int lvl = 0u; lvl < OWL_MULTI_HISTORY_LEVELS; ++lvl) {
        level_push_sample(&history->levels[lvl], sample, has_prev, prev_s);
    }

    history->last_seconds = sample.seconds;
    history->has_last = 1u;
    return OWL_MULTI_HIST_OK;
}

uint32_t OwlMultiHistoryCount(const OwlMultiHistory *history, OwlHistoryLevel level)
{
    if (!history || !level_valid(level)) {
        return 0u;
    }
    const OwlHistoryRing *ring = &history->levels[level];
    return (uint32_t)ring->count + (uint32_t)(ring->has_active ? 1u : 0u);
}

const OwlM4SummaryBucket *OwlMultiHistoryAt(const OwlMultiHistory *history,
                                            OwlHistoryLevel level,
                                            uint32_t index)
{
    if (!history || !level_valid(level)) {
        return NULL;
    }
    const OwlHistoryRing *ring = &history->levels[level];
    uint32_t total = (uint32_t)ring->count + (uint32_t)(ring->has_active ? 1u : 0u);
    if (index >= total) {
        return NULL;
    }
    if (index == ring->count && ring->has_active) {
        return &ring->active;
    }
    uint32_t first = ((uint32_t)ring->head + OWL_MULTI_HISTORY_CAPACITY - ring->count) %
                     OWL_MULTI_HISTORY_CAPACITY;
    return &ring->ring[(first + index) % OWL_MULTI_HISTORY_CAPACITY];
}

OwlMultiHistoryStatus OwlMultiHistoryQueryWindow(const OwlMultiHistory *history,
                                                 OwlHistoryLevel level,
                                                 uint32_t start_s,
                                                 uint32_t duration_s,
                                                 OwlM4SummaryBucket *out_buckets,
                                                 uint32_t max_out,
                                                 uint32_t *out_count)
{
    if (!history || !level_valid(level) || !out_count || (max_out > 0u && !out_buckets)) {
        return OWL_MULTI_HIST_ERR_INVALID_ARG;
    }
    *out_count = 0u;
    if (duration_s == 0u || max_out == 0u) {
        return OWL_MULTI_HIST_OK;
    }
    uint32_t end_s = (UINT32_MAX - start_s < duration_s) ? UINT32_MAX : (start_s + duration_s);
    uint32_t total = OwlMultiHistoryCount(history, level);
    uint32_t written = 0u;
    for (uint32_t i = 0u; i < total && written < max_out; ++i) {
        const OwlM4SummaryBucket *b = OwlMultiHistoryAt(history, level, i);
        if (!b) {
            break;
        }
        uint32_t b_end_s = (UINT32_MAX - b->bucket_start_s < b->span_s)
                               ? UINT32_MAX
                               : (b->bucket_start_s + b->span_s);
        if (b_end_s <= start_s || b->bucket_start_s >= end_s) {
            continue;
        }
        out_buckets[written++] = *b;
    }
    *out_count = written;
    return OWL_MULTI_HIST_OK;
}

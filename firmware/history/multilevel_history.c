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

static void bucket_merge_child(OwlM4SummaryBucket *parent, const OwlM4SummaryBucket *child)
{
    if (child->has_gap) {
        parent->has_gap = 1u;
    }
    uint32_t total_samples = (uint32_t)parent->sample_count + (uint32_t)child->sample_count;
    parent->sample_count = (total_samples > 0xFFFFu) ? 0xFFFFu : (uint16_t)total_samples;

    uint32_t total_valid = (uint32_t)parent->valid_count + (uint32_t)child->valid_count;
    parent->valid_count = (total_valid > 0xFFFFu) ? 0xFFFFu : (uint16_t)total_valid;

    if (!child->has_value) {
        parent->has_gap = 1u;
        return;
    }
    if (!parent->has_value) {
        parent->first = child->first;
        parent->last = child->last;
        parent->minimum = child->minimum;
        parent->maximum = child->maximum;
        parent->has_value = 1u;
        return;
    }
    parent->last = child->last;
    if (child->minimum.centi_celsius < parent->minimum.centi_celsius) {
        parent->minimum = child->minimum;
    }
    if (child->maximum.centi_celsius > parent->maximum.centi_celsius) {
        parent->maximum = child->maximum;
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

static void level_push_child_bucket(OwlMultiHistory *history,
                                    unsigned int lvl,
                                    const OwlM4SummaryBucket *child)
{
    if (lvl >= OWL_MULTI_HISTORY_LEVELS) {
        return;
    }
    OwlHistoryRing *ring = &history->levels[lvl];
    uint32_t idx = child->bucket_start_s / ring->span_s;

    if (!ring->has_active) {
        bucket_init(&ring->active, idx, ring->span_s);
        ring->active_index = idx;
        ring->has_active = 1u;
    } else if (idx > ring->active_index) {
        /* If child bucket is incomplete relative to expected span, mark gap. */
        uint32_t expected_children = ring->span_s / kLevelSpans[lvl - 1u];
        uint32_t prev_end_s = ring->active.bucket_start_s + ring->span_s;
        if (ring->active.sample_count == 0u ||
            (ring->active.has_value && (ring->active.last.seconds + kLevelSpans[lvl - 1u] < prev_end_s))) {
            ring->active.has_gap = 1u;
        }
        (void)expected_children;
        OwlM4SummaryBucket finalized = ring->active;
        ring_push_finalized(ring, &finalized);
        level_push_child_bucket(history, lvl + 1u, &finalized);

        if (idx > ring->active_index + 1u) {
            uint32_t gap_count = idx - (ring->active_index + 1u);
            uint32_t first_gap = ring->active_index + 1u;
            if (gap_count > OWL_MULTI_HISTORY_CAPACITY) {
                first_gap = idx - OWL_MULTI_HISTORY_CAPACITY;
            }
            for (uint32_t g = first_gap; g < idx; ++g) {
                OwlM4SummaryBucket gap_bucket;
                bucket_init(&gap_bucket, g, ring->span_s);
                gap_bucket.has_gap = 1u;
                ring_push_finalized(ring, &gap_bucket);
                level_push_child_bucket(history, lvl + 1u, &gap_bucket);
            }
        }

        bucket_init(&ring->active, idx, ring->span_s);
        ring->active_index = idx;
    }

    /* Detect skipped sub-slot within this parent bucket. */
    uint32_t child_offset_s = child->bucket_start_s - ring->active.bucket_start_s;
    uint32_t child_span_s = child->span_s;
    if (ring->active.sample_count == 0u && !ring->active.has_gap && child_offset_s > 0u) {
        ring->active.has_gap = 1u;
    }
    (void)child_span_s;

    bucket_merge_child(&ring->active, child);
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

    OwlHistoryRing *l0 = &history->levels[OWL_HIST_L0];
    uint32_t l0_idx = sample.seconds / l0->span_s;

    if (!l0->has_active) {
        bucket_init(&l0->active, l0_idx, l0->span_s);
        l0->active_index = l0_idx;
        l0->has_active = 1u;
        if (sample.seconds % l0->span_s != 0u) {
            l0->active.has_gap = 1u;
        }
    } else if (l0_idx > l0->active_index) {
        OwlM4SummaryBucket finalized = l0->active;
        ring_push_finalized(l0, &finalized);
        level_push_child_bucket(history, OWL_HIST_L1, &finalized);

        if (l0_idx > l0->active_index + 1u) {
            uint32_t first_gap = l0->active_index + 1u;
            uint32_t gap_count = l0_idx - first_gap;
            if (gap_count > OWL_MULTI_HISTORY_CAPACITY) {
                first_gap = l0_idx - OWL_MULTI_HISTORY_CAPACITY;
            }
            push_gap_range(l0, l0->active_index + 1u, l0_idx);
            for (uint32_t g = first_gap; g < l0_idx; ++g) {
                OwlM4SummaryBucket gap_bucket;
                bucket_init(&gap_bucket, g, l0->span_s);
                gap_bucket.has_gap = 1u;
                level_push_child_bucket(history, OWL_HIST_L1, &gap_bucket);
            }
        }

        bucket_init(&l0->active, l0_idx, l0->span_s);
        l0->active_index = l0_idx;
    }

    bucket_add_sample(&l0->active, sample);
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

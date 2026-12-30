#include <assert.h>
#include <stdio.h>
#include "multilevel_history.h"

static void test_null_and_monotonic(void)
{
    OwlMultiHistory h;
    OwlTemperatureSample s = { 10u, 2500, 1u };
    assert(OwlMultiHistoryPush(NULL, s) == OWL_MULTI_HIST_ERR_INVALID_ARG);
    assert(OwlMultiHistoryCount(NULL, OWL_HIST_L0) == 0u);
    assert(OwlMultiHistoryAt(NULL, OWL_HIST_L0, 0u) == NULL);

    OwlMultiHistoryInit(&h);
    assert(OwlMultiHistoryPush(&h, s) == OWL_MULTI_HIST_OK);
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 10u, 2600, 1u }) ==
           OWL_MULTI_HIST_ERR_DUPLICATE_TIME);
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 9u, 2400, 1u }) ==
           OWL_MULTI_HIST_ERR_NON_MONOTONIC);
    assert(h.last_seconds == 10u);
    assert(OwlMultiHistoryCount(&h, OWL_HIST_L0) == 1u);
}

static void test_zero_negative_and_invalid(void)
{
    OwlMultiHistory h;
    OwlMultiHistoryInit(&h);

    /* 0.00 C and negative temperatures are legal values. */
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 0u, 0, 1u }) == OWL_MULTI_HIST_OK);
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 3u, -1234, 1u }) == OWL_MULTI_HIST_OK);
    /* Invalid sample sets has_gap and must not pollute values. */
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 6u, 9999, 0u }) == OWL_MULTI_HIST_OK);
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 9u, 500, 1u }) == OWL_MULTI_HIST_OK);
    /* Advance to next L1 bucket (t=15s) to finalize L1[0]. */
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 15u, 100, 1u }) == OWL_MULTI_HIST_OK);

    const OwlM4SummaryBucket *l1_0 = OwlMultiHistoryAt(&h, OWL_HIST_L1, 0u);
    assert(l1_0 != NULL);
    assert(l1_0->bucket_start_s == 0u);
    assert(l1_0->span_s == OWL_HIST_SPAN_L1_S);
    assert(l1_0->has_value == 1u);
    assert(l1_0->has_gap == 1u);
    assert(l1_0->valid_count == 3u);
    assert(l1_0->first.centi_celsius == 0);
    assert(l1_0->first.seconds == 0u);
    assert(l1_0->minimum.centi_celsius == -1234);
    assert(l1_0->minimum.seconds == 3u);
    assert(l1_0->maximum.centi_celsius == 500);
    assert(l1_0->maximum.seconds == 9u);
    assert(l1_0->last.centi_celsius == 500);
    assert(l1_0->last.seconds == 9u);
}

static void test_24h_stream_and_narrow_spike(void)
{
    OwlMultiHistory h;
    OwlMultiHistoryInit(&h);

    /* 30000 samples * 3s = 90000s (> 24h) */
    for (uint32_t i = 0; i < 30000u; ++i) {
        uint32_t t = i * OWL_HIST_SPAN_L0_S;
        int16_t temp = 2200;
        /* Inject a narrow spike inside L3 bucket [720, 1440) at t=900s. */
        if (t == 900u) {
            temp = 4850;
        }
        assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ t, temp, 1u }) ==
               OWL_MULTI_HIST_OK);
    }

    assert(OwlMultiHistoryCount(&h, OWL_HIST_L0) == OWL_MULTI_HISTORY_CAPACITY + 1u);
    assert(OwlMultiHistoryCount(&h, OWL_HIST_L1) == OWL_MULTI_HISTORY_CAPACITY + 1u);
    assert(OwlMultiHistoryCount(&h, OWL_HIST_L2) == OWL_MULTI_HISTORY_CAPACITY + 1u);
    assert(OwlMultiHistoryCount(&h, OWL_HIST_L3) == OWL_MULTI_HISTORY_CAPACITY + 1u);

    /* Check L3 spike bucket is retained because total duration is 90000s = 125 L3 buckets
     * (125 - 120 = 5, so bucket 1 at 720s rolled off; verify query window works). */
    OwlM4SummaryBucket out[16];
    uint32_t count = 0u;
    assert(OwlMultiHistoryQueryWindow(&h, OWL_HIST_L3, 86400u, 3600u, out, 16u, &count) ==
           OWL_MULTI_HIST_OK);
    assert(count > 0u);
    for (uint32_t i = 1u; i < count; ++i) {
        assert(out[i].bucket_start_s > out[i - 1u].bucket_start_s);
        assert(out[i].bucket_start_s % OWL_HIST_SPAN_L3_S == 0u);
    }

    /* Fresh instance to verify narrow spike inside L3[1] ([720, 1440)) is preserved. */
    OwlMultiHistoryInit(&h);
    for (uint32_t t = 0u; t <= 1440u; t += OWL_HIST_SPAN_L0_S) {
        int16_t temp = (t == 900u) ? 4850 : 2200;
        assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ t, temp, 1u }) ==
               OWL_MULTI_HIST_OK);
    }
    const OwlM4SummaryBucket *l3_1 = OwlMultiHistoryAt(&h, OWL_HIST_L3, 1u);
    assert(l3_1 != NULL);
    assert(l3_1->bucket_start_s == 720u);
    assert(l3_1->maximum.centi_celsius == 4850);
    assert(l3_1->maximum.seconds == 900u);
}

static void test_huge_time_jump_and_recovery(void)
{
    OwlMultiHistory h;
    OwlMultiHistoryInit(&h);

    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 0u, 2100, 1u }) == OWL_MULTI_HIST_OK);
    /* Jump far beyond L3 capacity (500000s > 120 * 720s = 86400s).
     * Because all levels are updated synchronously on every Push, L3 must
     * immediately expose the recovered active bucket containing 2300. */
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 500001u, 2300, 1u }) ==
           OWL_MULTI_HIST_OK);

    uint32_t l3_count = OwlMultiHistoryCount(&h, OWL_HIST_L3);
    assert(l3_count == OWL_MULTI_HISTORY_CAPACITY + 1u);
    const OwlM4SummaryBucket *last_gap = OwlMultiHistoryAt(&h, OWL_HIST_L3, OWL_MULTI_HISTORY_CAPACITY - 1u);
    assert(last_gap != NULL && last_gap->has_gap == 1u && last_gap->has_value == 0u);
    const OwlM4SummaryBucket *active = OwlMultiHistoryAt(&h, OWL_HIST_L3, OWL_MULTI_HISTORY_CAPACITY);
    assert(active != NULL && active->has_value == 1u && active->first.centi_celsius == 2300);
}

static void test_immediate_visibility_across_all_levels(void)
{
    OwlMultiHistory h;
    OwlMultiHistoryInit(&h);

    /* First sample at t=0 must be immediately visible in L0..L3. */
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 0u, 2150, 1u }) == OWL_MULTI_HIST_OK);
    for (int lvl = 0; lvl < (int)OWL_MULTI_HISTORY_LEVELS; ++lvl) {
        assert(OwlMultiHistoryCount(&h, (OwlHistoryLevel)lvl) == 1u);
        const OwlM4SummaryBucket *b = OwlMultiHistoryAt(&h, (OwlHistoryLevel)lvl, 0u);
        assert(b != NULL && b->has_value == 1u && b->last.seconds == 0u &&
               b->last.centi_celsius == 2150);
    }

    /* Stream 3s samples through t=3, 15, 60, 720 and check immediate visibility at each boundary. */
    for (uint32_t t = 3u; t <= 720u; t += OWL_HIST_SPAN_L0_S) {
        int16_t v = (int16_t)(2000 + (int)(t % 100u));
        assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ t, v, 1u }) == OWL_MULTI_HIST_OK);
        if (t == 60u) {
            const OwlM4SummaryBucket *l3 = OwlMultiHistoryAt(&h, OWL_HIST_L3, 0u);
            assert(OwlMultiHistoryCount(&h, OWL_HIST_L3) == 1u);
            assert(l3 != NULL && l3->has_value == 1u && l3->last.seconds == 60u &&
                   l3->last.centi_celsius == v);
        }
        if (t == 720u) {
            assert(OwlMultiHistoryCount(&h, OWL_HIST_L3) == 2u);
            const OwlM4SummaryBucket *l3_0 = OwlMultiHistoryAt(&h, OWL_HIST_L3, 0u);
            const OwlM4SummaryBucket *l3_1 = OwlMultiHistoryAt(&h, OWL_HIST_L3, 1u);
            assert(l3_0 != NULL && l3_0->bucket_start_s == 0u && l3_0->last.seconds == 717u);
            assert(l3_1 != NULL && l3_1->bucket_start_s == 720u && l3_1->first.seconds == 720u &&
                   l3_1->last.centi_celsius == v);
        }
    }
}

static void test_current_bucket_spike_invalid_and_skip(void)
{
    OwlMultiHistory h;
    OwlMultiHistoryInit(&h);

    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 0u, 2200, 1u }) == OWL_MULTI_HIST_OK);
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 3u, 5100, 1u }) == OWL_MULTI_HIST_OK);
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 6u, 9999, 0u }) == OWL_MULTI_HIST_OK);
    /* Skip slot 9s -> 12s. */
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ 12u, 1800, 1u }) == OWL_MULTI_HIST_OK);

    /* Without pushing a next-bucket sample, L1..L3 must immediately show peak/valley/gap. */
    for (int lvl = OWL_HIST_L1; lvl < (int)OWL_MULTI_HISTORY_LEVELS; ++lvl) {
        assert(OwlMultiHistoryCount(&h, (OwlHistoryLevel)lvl) == 1u);
        const OwlM4SummaryBucket *b = OwlMultiHistoryAt(&h, (OwlHistoryLevel)lvl, 0u);
        assert(b != NULL && b->has_value == 1u && b->has_gap == 1u);
        assert(b->maximum.centi_celsius == 5100 && b->maximum.seconds == 3u);
        assert(b->minimum.centi_celsius == 1800 && b->minimum.seconds == 12u);
        assert(b->valid_count == 3u && b->sample_count == 4u);
    }
}

static void test_unaligned_and_uint32_max_window(void)
{
    OwlMultiHistory h;
    OwlMultiHistoryInit(&h);

    /* Unaligned 3s stream inside L0/L1. */
    for (uint32_t t = 1u; t <= 16u; t += OWL_HIST_SPAN_L0_S) {
        assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ t, 2300, 1u }) == OWL_MULTI_HIST_OK);
    }
    const OwlM4SummaryBucket *l0_0 = OwlMultiHistoryAt(&h, OWL_HIST_L0, 0u);
    assert(l0_0 != NULL && l0_0->has_value == 1u && l0_0->first.seconds == 1u);

    /* Near UINT32_MAX query window saturation must not overflow. */
    OwlMultiHistoryInit(&h);
    uint32_t near_max = UINT32_MAX - 5u;
    assert(OwlMultiHistoryPush(&h, (OwlTemperatureSample){ near_max, 2400, 1u }) == OWL_MULTI_HIST_OK);
    OwlM4SummaryBucket out[4];
    uint32_t count = 0u;
    assert(OwlMultiHistoryQueryWindow(&h, OWL_HIST_L3, UINT32_MAX - 10u, 100u, out, 4u, &count) ==
           OWL_MULTI_HIST_OK);
    assert(count == 1u && out[0].last.seconds == near_max && out[0].last.centi_celsius == 2400);
}

int main(void)
{
    test_null_and_monotonic();
    test_zero_negative_and_invalid();
    test_24h_stream_and_narrow_spike();
    test_huge_time_jump_and_recovery();
    test_immediate_visibility_across_all_levels();
    test_current_bucket_spike_invalid_and_skip();
    test_unaligned_and_uint32_max_window();
    puts("Multilevel history: OK");
    return 0;
}

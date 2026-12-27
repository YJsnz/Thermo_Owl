#include "temperature_history.h"

void OwlHistoryPush(OwlTemperatureHistory *history, OwlTemperatureSample sample)
{
    history->samples[history->head] = sample;
    history->head = (history->head + 1u) % OWL_HISTORY_CAPACITY;
    if (history->count < OWL_HISTORY_CAPACITY) {
        history->count++;
    }
}

const OwlTemperatureSample *OwlHistoryAt(const OwlTemperatureHistory *history, unsigned int index)
{
    if (index >= history->count) {
        return 0;
    }
    unsigned int first = (history->head + OWL_HISTORY_CAPACITY - history->count) % OWL_HISTORY_CAPACITY;
    return &history->samples[(first + index) % OWL_HISTORY_CAPACITY];
}

OwlTemperatureSample OwlSimulatedTemperature(uint32_t seconds)
{
    /* Integer waves make the same demonstration reproducible on host and board. */
    uint32_t slot = seconds / OWL_SAMPLE_SECONDS;
    int wave = (int)(slot % 40u);
    int ripple = (int)(slot % 12u);
    if (wave > 20) wave = 40 - wave;
    if (ripple > 6) ripple = 12 - ripple;
    OwlTemperatureSample sample = {
        seconds, (int16_t)(2200 + wave * 25 + ripple * 15), (uint8_t)(slot % 37u != 18u)
    };
    return sample;
}

void OwlSeedSimulation(OwlTemperatureHistory *history)
{
    history->head = 0;
    history->count = 0;
    for (uint32_t t = 0; t <= OWL_WINDOW_SECONDS; t += OWL_SAMPLE_SECONDS) {
        OwlHistoryPush(history, OwlSimulatedTemperature(t));
    }
}

OwlM4Bucket OwlHistorySummarize(const OwlTemperatureHistory *history,
                                uint32_t start, uint32_t duration)
{
    OwlM4Bucket bucket = {0};
    uint32_t previous = 0;
    int seen = 0;
    for (unsigned int i = 0; i < history->count; ++i) {
        const OwlTemperatureSample *sample = OwlHistoryAt(history, i);
        uint32_t offset = sample->seconds - start;
        if (offset >= duration) continue;
        if ((!seen && offset != 0) ||
            (seen && (offset <= previous || offset - previous > OWL_SAMPLE_SECONDS))) {
            bucket.has_gap = 1;
        }
        seen = 1;
        previous = offset;
        if (!sample->valid) {
            bucket.has_gap = 1;
            continue;
        }
        if (!bucket.has_value) {
            bucket.first = bucket.minimum = bucket.maximum = *sample;
            bucket.has_value = 1;
        }
        bucket.last = *sample;
        if (sample->centi_celsius < bucket.minimum.centi_celsius) bucket.minimum = *sample;
        if (sample->centi_celsius > bucket.maximum.centi_celsius) bucket.maximum = *sample;
    }
    if (!seen || duration - previous > OWL_SAMPLE_SECONDS) bucket.has_gap = 1;
    return bucket;
}

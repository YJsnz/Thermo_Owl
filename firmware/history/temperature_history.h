#ifndef OWL_TEMPERATURE_HISTORY_H
#define OWL_TEMPERATURE_HISTORY_H

#include <stdint.h>

#define OWL_HISTORY_CAPACITY 120u
#define OWL_SAMPLE_SECONDS 3u
#define OWL_WINDOW_SECONDS 300u

typedef struct {
    uint32_t seconds;
    int16_t centi_celsius;
    uint8_t valid;
} OwlTemperatureSample;

typedef struct {
    OwlTemperatureSample samples[OWL_HISTORY_CAPACITY];
    unsigned int head;
    unsigned int count;
} OwlTemperatureHistory;

/* M4 keeps the original timestamps. A bucket containing a missing sample must
 * not be drawn as one continuous line. */
typedef struct {
    OwlTemperatureSample first, last, minimum, maximum;
    uint8_t has_value, has_gap;
} OwlM4Bucket;

void OwlHistoryPush(OwlTemperatureHistory *history, OwlTemperatureSample sample);
const OwlTemperatureSample *OwlHistoryAt(const OwlTemperatureHistory *history, unsigned int index);
OwlTemperatureSample OwlSimulatedTemperature(uint32_t seconds);
void OwlSeedSimulation(OwlTemperatureHistory *history);
OwlM4Bucket OwlHistorySummarize(const OwlTemperatureHistory *history,
                                uint32_t start, uint32_t duration);

#endif

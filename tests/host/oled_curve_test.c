#include <assert.h>
#include <string.h>
#include "temperature_history.h"
#include "oled_curve.h"

static int PixelAt(const uint8_t *frame, int x, int y)
{
    return (frame[(y / 8) * OWL_OLED_WIDTH + x] >> (y % 8)) & 1;
}

static void Push(OwlTemperatureHistory *history, uint32_t time, int temperature, int valid)
{
    OwlTemperatureSample sample = {time, (int16_t)temperature, (uint8_t)valid};
    OwlHistoryPush(history, sample);
}

int main(void)
{
    OwlTemperatureHistory history = {0};
    uint8_t frame[OWL_OLED_BYTES], again[OWL_OLED_BYTES];
    OwlSeedSimulation(&history);
    assert(history.count == 101);
    assert(OwlHistoryAt(&history, 100)->seconds == 300);
    assert(OwlHistoryAt(&history, 101) == 0);
    assert(!OwlHistoryAt(&history, 18)->valid);
    OwlRenderSimulatedCurve(frame, &history, 300);
    OwlRenderSimulatedCurve(again, &history, 300);
    assert(memcmp(frame, again, sizeof(frame)) == 0);
    assert(PixelAt(frame, 17, 13) && PixelAt(frame, 126, 52));

    memset(&history, 0, sizeof(history));
    Push(&history, 0, -500, 1);
    Push(&history, 3, 1000, 0);
    Push(&history, 6, 0, 1);
    OwlM4Bucket bucket = OwlHistorySummarize(&history, 0, 9);
    assert(bucket.has_value && bucket.has_gap);
    assert(bucket.minimum.centi_celsius == -500 && bucket.last.seconds == 6);
    OwlRenderSimulatedCurve(frame, &history, 6);
    /* Zero is in the expanded scale. A missing sample must not connect points. */
    assert(PixelAt(frame, 126, 46));
    assert(!PixelAt(frame, 125, 49));

    memset(&history, 0, sizeof(history));
    Push(&history, UINT32_MAX - 2u, -500, 1);
    Push(&history, 0, 2500, 1);
    bucket = OwlHistorySummarize(&history, UINT32_MAX - 2u, 6);
    assert(bucket.has_value && !bucket.has_gap);
    assert(bucket.minimum.centi_celsius == -500 && bucket.maximum.centi_celsius == 2500);
    OwlRenderSimulatedCurve(frame, &history, 0);
    assert(PixelAt(frame, 126, 19));
    for (unsigned int i = 0; i < OWL_HISTORY_CAPACITY + 5u; ++i) {
        Push(&history, i * 3u, 2300, 1);
    }
    assert(history.count == OWL_HISTORY_CAPACITY);
    assert(OwlHistoryAt(&history, 0)->seconds == 15);
    bucket = OwlHistorySummarize(&history, 10000, 15);
    assert(!bucket.has_value && bucket.has_gap);
    return 0;
}

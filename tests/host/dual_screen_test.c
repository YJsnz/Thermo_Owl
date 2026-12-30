/* Deterministic 10 ms steps, no threads, hardware or simulated motor output. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "air_handoff.h"
#include "kalman_temp.h"
#include "input_dispatch.h"
#include "oled_curve.h"
#include "ssd1309.h"
#include "simulated_field.h"
#include "tft_isotherms.h"

static unsigned tick, stop_calls, oled_writes, starts, blocked, switches, discarded;
static OwlMapLayer requested;
static OwlOledRequest page = {OWL_TEMP_PAGE, 300};
static OwlTemperatureHistory history;
static OwlSsd1309 oled;
static OwlField grid;
static uint8_t screen[480 * 320 * 2], expected[sizeof screen];

static int Write(void *ctx, const uint8_t *bytes, size_t length)
{
    (void)ctx;
    assert(length > 1 && (bytes[0] == 0 || bytes[0] == 0x40));
    if (bytes[0] == 0x40) ++oled_writes;
    return 0;
}

static bool Display(void *ctx, OwlOledRequest req, bool prompt)
{
    (void)ctx;
    assert(!prompt);
    if (tick >= 90 && tick < 222) {
        ++blocked;
        return false;
    }
    page = req;
    return true;
}

static bool Layer(void *ctx, OwlMapLayer value)
{
    (void)ctx;
    requested = value;
    ++switches;
    return true;
}

static bool Stop(void *ctx, OwlControlRequest req)
{
    (void)ctx;
    assert(req.target.session == 1 && req.target.generation == 7 && req.target.active);
    assert(req.time_ms == 2020 && tick == 202 + stop_calls);
    if (++stop_calls == 1) return false; /* owner unavailable */
    /* The simulated owner confirms generation 7 has ended. */
    ++discarded;
    return true;
}

static bool Start(void *ctx, OwlControlRequest req)
{
    (void)ctx;
    (void)req;
    ++starts;
    return true;
}

static unsigned Keys(void)
{
    if (tick >= 10 && tick < 16) return OWL_BUTTON_F2;
    if (tick >= 90 && tick < 96) return OWL_BUTTON_F1;
    if (tick >= 120 && tick < 235) return OWL_BUTTON_F2;
    if (tick >= 240 && tick < 330) return OWL_BUTTON_F1 | OWL_BUTTON_F2;
    if ((tick >= 1360 && tick < 1366) || (tick >= 1420 && tick < 1426))
        return OWL_BUTTON_F2;
    return 0;
}

int main(void)
{
    const OwlInputPorts ports = {NULL, Stop, Start, Display, Layer};
    OwlInputDispatch input;
    OwlDispatchInit(&input);
    OwlAirHandoff air;
    OwlCusumConfig cfg = {{OWL_AIR_TEMP,-4000,8000,3000}, 2,6000,9000,10,0.5,5};
    OwlKalmanTemp kf;
    OwlKalmanTempConfig tuning;
    OwlKalmanTempConfigDefault(&tuning);
    assert(OwlAirInit(&air, &cfg, 1) && !OwlKalmanTempInit(&kf, &tuning));
    assert(!OwlSsd1309Init(&oled, Write, NULL));
    oled_writes = 0;
    unsigned changes = 0, gaps = 0, draws = 0;
    OwlTftLayer frame_layer = OWL_TFT_HEAT;
    for (tick = 0; tick < 2000; ++tick) {
        uint32_t ms = tick * 10;
        OwlScanSnapshot scan = {1, tick < 180 ? 7u : 8u, 2, tick < 180, true, true};
        OwlDispatchResult result = OwlDispatchPoll(&input, &ports, ms, true, Keys(), scan);
        if (tick == 202 || tick == 203) {
            assert(input.oled_pending && blocked);
            assert(result == (tick == 202 ? OWL_DISPATCH_STOP_PENDING : OWL_DISPATCH_STOP_SENT));
        }
        if (tick == 222) assert(page.page == OWL_RH_PAGE);
        if (tick == 322) assert(page.page == OWL_TEMP_PAGE && requested == OWL_HEAT);

        if (tick == 1550) {
            assert(frame_layer == OWL_TFT_DIFF);
            assert(OwlAirSettleMissing(&air, 1, 15000, ms));
            assert(!OwlKalmanTempStepMissing(&kf, 15000));
            OwlHistoryPush(&history, (OwlTemperatureSample){15, 0, false});
            ++gaps;
        }
        if (tick == 1600) {
            OwlSample late = {1, 5, 15000, OWL_AIR_TEMP, 2700, OWL_CENTI_C, 0};
            OwlAirResult r = OwlAirStep(&air, late, ms);
            assert(r.action == OWL_AIR_SKIP && (r.signal.sample.flags & OWL_STALE));
            assert(kf.last_ts_ms == 15000 && kf.missing_count == 1);
            assert(history.count == 6 && !OwlHistoryAt(&history, 5)->valid);
        }
        if (tick % 300 == 0 && tick != 1500) {
            OwlSample s = {1, tick/300, ms, OWL_AIR_TEMP, tick < 600 ? 2200 : 2500,
                           OWL_CENTI_C, tick == 900 ? OWL_CHECKSUM : 0};
            OwlAirResult r = OwlAirStep(&air, s, ms);
            assert(r.action != OWL_AIR_SKIP);
            bool valid = r.action == OWL_AIR_MEASURE;
            if (valid) {
                int hint = r.signal.change != OWL_NO_CHANGE;
                changes += hint;
                assert(!OwlKalmanTempUpdate(&kf, ms, r.temp_c, hint, NULL));
            } else {
                ++gaps;
                assert(!OwlKalmanTempStepMissing(&kf, ms));
            }
            OwlHistoryPush(&history, (OwlTemperatureSample){ms/1000, (int16_t)s.value, valid});
        }
        if (tick % 20 == 0 && page.page == OWL_TEMP_PAGE) {
            uint8_t buf[OWL_OLED_BYTES];
            OwlRenderSimulatedCurve(buf, &history, ms/1000);
            assert(!OwlSsd1309Refresh(&oled, buf) && !memcmp(buf, oled.previous, sizeof buf));
            ++draws;
        }

        unsigned row = (tick % 40) * 8;
        if (!row) {
            frame_layer = (OwlTftLayer)requested;
            OwlGenerateField(&grid, tick/40);
            assert(!OwlRenderLayerRows(&grid, frame_layer, 0, 320, expected, sizeof expected));
            if (frame_layer == OWL_TFT_DIFF) {
                /* The NULL-layer render above is the NO DATA reference. */
                grid.has_cells = true;
                OwlMapCellsInit(&grid.cells);
                grid.cells.risk[10] = 1;
            }
        }
        assert(!OwlRenderLayerRows(&grid, frame_layer, row, 8,
                                    screen + row*960, OWL_TFT_TILE_BYTES));
        if (row == 312) assert(!memcmp(screen, expected, sizeof expected));
    }
    assert(changes == 1 && gaps == 2 && history.count == 7);
    assert(!OwlHistoryAt(&history, 3)->valid && OwlHistoryAt(&history, 4)->valid);
    assert(!OwlHistoryAt(&history, 5)->valid && OwlHistoryAt(&history, 6)->valid);
    assert(kf.last_ts_ms == 18000 && !kf.missing_count);
    assert(draws && oled_writes && switches == 4 && stop_calls == 2 && discarded == 1 && !starts);
    printf("SIM: 20 s, 50 TFT frames, 2000 tiles, %u OLED renders, %u blocked requests, "
           "2 gaps, 1 late sample skipped, 1 change, obsolete STOP acknowledged, 0 starts\n",
           draws, blocked);
}

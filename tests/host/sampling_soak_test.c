/* Fixed 3 s slots. Host time is virtual, including a 32-bit clock wrap. */
#include "air_handoff.h"
#include "kalman_temp.h"
#include "sim_panel.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>

enum { PERIOD = 120, SLOTS = 7 * 24 * 60 * 60 / 3 };
static OwlAirHandoff air;
static OwlKalmanTemp kf;
static OwlTemperatureHistory history;
static OwlSsd1309 display;
static SimBus bus;
static uint8_t frame[OWL_OLED_BYTES];

static void Rejected(OwlSample s, uint32_t now)
{
    OwlAirHandoff saved = air;
    OwlAirResult r = OwlAirStep(&air, s, now);
    assert(r.action == OWL_AIR_SKIP && (r.signal.sample.flags & OWL_STALE));
    assert(!r.signal.accepted && r.signal.change == OWL_NO_CHANGE);
    assert(air.time_ms == saved.time_ms && air.seq == saved.seq);
    assert(air.detector.count == saved.detector.count &&
           air.detector.last_ms == saved.detector.last_ms &&
           air.detector.up == saved.detector.up && air.detector.down == saved.detector.down);
}

int main(int argc, char **argv)
{
    const OwlCusumConfig config = {{OWL_AIR_TEMP,-4000,8000,600},8,6000,9000,10,0.5,5};
    OwlKalmanTempConfig tuning;
    OwlKalmanTempConfigDefault(&tuning);
    assert(OwlAirInit(&air, &config, 9) && !OwlKalmanTempInit(&kf, &tuning));
    assert(!OwlSsd1309Init(&display, SimWrite, &bus));
    FILE *capture = argc > 1 ? fopen(argv[1], "wb") : NULL;
    assert(argc == 1 || capture);
    unsigned up = 0, down = 0, gaps = 0, recovered = 0, rejected = 0, delayed = 0;
    for (unsigned i = 0; i < SLOTS; ++i) {
        unsigned phase = i % PERIOD;
        uint32_t ms = UINT32_MAX - 211000u + 3000u * i;
        int v = (phase >= 24 && phase < 52 ? 2600 : 2300) + (int)(phase * 7 % 9) - 4;
        OwlSample s = {9, UINT32_MAX - 94u + i, ms, OWL_AIR_TEMP, v, OWL_CENTI_C, 0};
        bool unplugged = phase >= 70 && phase <= 72;
        bool absent = unplugged || phase == 90 || phase == 96 || phase == 112;
        bool valid = !absent && phase != 83;
        OwlChange event = OWL_NO_CHANGE;
        if (absent) {
            assert(OwlAirSettleMissing(&air, 9, ms, ms + 500));
            assert(!OwlAirSettleMissing(&air, 9, ms, ms + 501));
            if (phase == 96 || phase == 112) {
                Rejected(s, ms + (phase == 96 ? 550 : 900));
                ++rejected;
            }
        } else {
            if (phase == 83) s.flags = OWL_CHECKSUM;
            unsigned lag = phase == 106 ? 350 : 0;
            delayed += lag != 0;
            OwlAirResult r = OwlAirStep(&air, s, ms + lag);
            assert(r.action == (valid ? OWL_AIR_MEASURE : OWL_AIR_MISSING));
            assert(r.signal.sample.value == v && r.signal.sample.t_mono_ms == ms);
            if (!valid) assert(r.signal.sample.flags & OWL_INVALID);
            event = r.signal.change;
            if (valid) {
                OwlKalmanStepResult step;
                assert(!OwlKalmanTempUpdate(&kf, ms, r.temp_c, event != OWL_NO_CHANGE, &step));
                assert(isfinite(step.est_temp_c) && !kf.missing_count);
                if (phase == 73) {
                    assert(step.reinitialized && air.detector.count == 1);
                    ++recovered;
                }
            }
            if (phase == 100) { Rejected(s, ms + 100); ++rejected; }
        }
        if (!valid) {
            assert(!OwlKalmanTempStepMissing(&kf, ms));
            ++gaps;
        }
        assert(!kf.error_count && !!kf.disconnected == (phase == 72));
        assert(event == (phase == 24 ? OWL_RISE : phase == 52 ? OWL_FALL : OWL_NO_CHANGE));
        up += event == OWL_RISE;
        down += event == OWL_FALL;
        uint32_t seconds = i * 3;
        OwlHistoryPush(&history, (OwlTemperatureSample){seconds, valid ? (int16_t)v : 0, valid});
        SimCurve(frame, &history, seconds, event, kf.disconnected);
        assert(!OwlSsd1309Refresh(&display, frame));
        assert(!memcmp(bus.ram, frame, sizeof frame));
        /* Independent byte check for UP, DOWN, OFF, GAP and OK on the bus. */
        static const uint8_t labels[][16] = {
            {62,32,62,0,62,10,14}, {62,34,28,0,62,34,62,0,62,16,62,0,62,2,60},
            {62,34,62,0,62,10,2,0,62,10,2}, {62,34,58,0,60,10,60,0,62,10,14},
            {62,34,62,0,62,8,54}
        };
        unsigned label = phase == 24 ? 0 : phase == 52 ? 1 : phase == 72 ? 2 : !valid ? 3 : 4;
        assert(!memcmp(bus.ram + 52, labels[label], 16));
        if (capture && i >= PERIOD && i < PERIOD * 2)
            assert(fwrite(bus.ram, 1, sizeof frame, capture) == sizeof frame);
    }
    if (capture) assert(!fclose(capture));
    assert(history.count == OWL_HISTORY_CAPACITY);
    assert(OwlHistoryAt(&history, 0)->seconds == (SLOTS - OWL_HISTORY_CAPACITY) * 3);
    assert(up == SLOTS / PERIOD && down == up && gaps == 7 * up && recovered == up);
    assert(rejected == 3 * up && delayed == up);
    printf("7 virtual days: %u slots, %u UP, %u DOWN, %u gaps, %u recoveries, "
           "%u suppressed, %u delayed accepted, %u OLED packets, 0 unexpected alarms\n",
           SLOTS, up, down, gaps, recovered, rejected, delayed, bus.packets);
}

#include <assert.h>
#include <stdio.h>
#include "input_task.h"

static OwlInputState s;
static uint32_t now;
static bool calibrated, active;

static OwlInputEvent Run(unsigned mask, unsigned n, OwlInputAction expected)
{
    OwlInputEvent e = {0};
    for (unsigned i = 0; i < n; ++i) {
        e = OwlInputPoll(&s, now, true, mask, calibrated, active);
        assert(e.action == (i+1 == n ? expected : OWL_INPUT_NONE));
        now += 10;
    }
    return e;
}

static OwlInputEvent Press(unsigned mask, unsigned samples, OwlInputAction expected)
{
    if (samples >= 83) {
        OwlInputEvent e = Run(mask, 83, expected);
        Run(mask, samples - 83, OWL_INPUT_NONE);
        Run(0, 3, OWL_INPUT_NONE);
        return e;
    }
    Run(mask, samples, OWL_INPUT_NONE);
    return Run(0, 3, expected);
}

static void TestF2Intent(void)
{
    OwlInputInit(&s);
    calibrated = true;
    active = false;
    Run(0, 3, OWL_INPUT_NONE);

    /* Dot review of 093c5aa: scan ends 60 polls into the 83-poll hold. */
    active = true;
    Run(OWL_BUTTON_F2, 60, OWL_INPUT_NONE);
    active = false;
    Run(OWL_BUTTON_F2, 23, OWL_STOP_REQUEST);
    Run(OWL_BUTTON_F2, 100, OWL_INPUT_NONE);
    Run(0, 2, OWL_INPUT_NONE);
    Run(OWL_BUTTON_F2, 100, OWL_INPUT_NONE); /* incomplete release */
    Run(0, 3, OWL_INPUT_NONE);
    Press(OWL_BUTTON_F2, 83, OWL_START_REQUEST);

    /* Stop acknowledged after the event, with F2 still physically down. */
    active = true;
    Run(OWL_BUTTON_F2, 83, OWL_STOP_REQUEST);
    active = false;
    Run(OWL_BUTTON_F2, 150, OWL_INPUT_NONE);
    Run(0, 3, OWL_INPUT_NONE);

    calibrated = false;
    Run(OWL_BUTTON_F2, 60, OWL_INPUT_NONE);
    calibrated = true;
    Run(OWL_BUTTON_F2, 23, OWL_NEED_CALIBRATION);
    Run(OWL_BUTTON_F2, 100, OWL_INPUT_NONE);
    Run(0, 3, OWL_INPUT_NONE);

    /* A single adverse snapshot at any position must veto a start, even
     * during debounce. STOP takes precedence over loss of calibration. */
    static const struct {
        bool busy, valid;
        OwlInputAction expected;
    } cases[] = {
        {true, true, OWL_STOP_REQUEST},
        {false, false, OWL_NEED_CALIBRATION},
        {true, false, OWL_STOP_REQUEST}
    };
    for (unsigned i = 0; i < 83; ++i) {
        for (unsigned j = 0; j < sizeof cases / sizeof cases[0]; ++j) {
            Run(OWL_BUTTON_F2, i, OWL_INPUT_NONE);
            active = cases[j].busy;
            calibrated = cases[j].valid;
            Run(OWL_BUTTON_F2, 1, i == 82 ? cases[j].expected : OWL_INPUT_NONE);
            active = false;
            calibrated = true;
            if (i < 82) Run(OWL_BUTTON_F2, 82 - i, cases[j].expected);
            Run(0, 3, OWL_INPUT_NONE);
        }
    }

    /* A rejected two-sample candidate cannot taint a fresh press. */
    active = true;
    Run(OWL_BUTTON_F2, 2, OWL_INPUT_NONE);
    Run(0, 3, OWL_INPUT_NONE);
    active = false;
    Press(OWL_BUTTON_F2, 83, OWL_START_REQUEST);

    /* Long event coincides with debounced release at exactly 800 ms. */
    active = true;
    Run(OWL_BUTTON_F2, 80, OWL_INPUT_NONE);
    active = false;
    Run(0, 3, OWL_STOP_REQUEST);
    Press(OWL_BUTTON_F2, 80, OWL_START_REQUEST);

    /* Short presses and chords keep their own meaning and clear history. */
    active = true;
    Press(OWL_BUTTON_F2, 12, OWL_TFT_REQUEST);
    active = false;
    Press(OWL_BUTTON_F2, 83, OWL_START_REQUEST);
    active = true;
    Run(OWL_BUTTON_F2, 20, OWL_INPUT_NONE);
    active = false;
    Press(OWL_BUTTON_F1 | OWL_BUTTON_F2, 83, OWL_HOME);
    Press(OWL_BUTTON_F2, 83, OWL_START_REQUEST);
}

int main(void)
{
    OwlInputInit(&s);
    calibrated = true;
    Run(2, 100, OWL_INPUT_NONE); /* stuck on boot */
    Run(0, 3, OWL_INPUT_NONE);
    Run(1, 2, OWL_INPUT_NONE);
    Run(0, 4, OWL_INPUT_NONE);
    assert(Press(1, 79, OWL_OLED_REQUEST).oled.page == OWL_RH_PAGE);
    assert(Press(1, 5, OWL_OLED_REQUEST).oled.page == OWL_LUX_PAGE);
    assert(Press(1, 5, OWL_OLED_REQUEST).oled.page == OWL_DIAG_PAGE);
    assert(Press(1, 5, OWL_OLED_REQUEST).oled.page == OWL_TEMP_PAGE);
    const unsigned win[] = {1800, 7200, 86400, 300};
    for (unsigned i = 0; i < 4; ++i)
        assert(Press(1, 80, OWL_OLED_REQUEST).oled.window_seconds == win[i]);
    for (unsigned i = 1; i <= 5; ++i)
        assert(Press(2, 3, OWL_TFT_REQUEST).layer == i % 5);
    Press(2, 79, OWL_TFT_REQUEST);
    Press(2, 80, OWL_START_REQUEST);
    Press(2, 200, OWL_START_REQUEST);
    calibrated = false;
    Press(2, 100, OWL_NEED_CALIBRATION);
    active = true;
    Press(2, 100, OWL_STOP_REQUEST);
    Press(1, 5, OWL_OLED_REQUEST);
    Press(1, 90, OWL_OLED_REQUEST);
    Run(2, 82, OWL_INPUT_NONE);
    OwlInputEvent e = Run(3, 83, OWL_HOME);
    assert(e.oled.page == OWL_TEMP_PAGE && e.oled.window_seconds == 300 && e.layer == OWL_HEAT);
    Run(2, 100, OWL_INPUT_NONE);
    Run(0, 3, OWL_INPUT_NONE);
    Press(3, 12, OWL_INPUT_NONE);
    Run(3, 20, OWL_INPUT_NONE);
    Run(2, 105, OWL_INPUT_NONE);
    Run(0, 3, OWL_INPUT_NONE);
    Run(2, 45, OWL_INPUT_NONE);
    assert(!OwlInputPoll(&s, now, false, 0, true, false).action);
    Run(2, 90, OWL_INPUT_NONE);
    Run(0, 3, OWL_INPUT_NONE);
    Run(2, 40, OWL_INPUT_NONE);
    now += 1000;
    Run(2, 100, OWL_INPUT_NONE);
    OwlInputInit(&s);
    now = UINT32_MAX - 400;
    Run(0, 3, OWL_INPUT_NONE);
    Press(2, 90, OWL_STOP_REQUEST);
    TestF2Intent();
    puts("F2: 60+23 STOP, calibration changes, 249 transient cases, no automatic restart OK");
    puts("InputTask: debounce, modes, 790/800 ms, chord, lockout, stop and wrap OK");
}

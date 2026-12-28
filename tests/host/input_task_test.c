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
    puts("InputTask: debounce, modes, 790/800 ms, chord, lockout, stop and wrap OK");
}

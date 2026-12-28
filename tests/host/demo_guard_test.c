#include <assert.h>
#include <stdio.h>

#include "demo_guard.h"

int main(void)
{
    /* 1. Mode mutex matrix. */
    assert(OwlDemoIsCommandAllowed(OWL_DEMO_IDLE, OWL_CMD_CAL_DEFAULT) == 1);
    assert(OwlDemoIsCommandAllowed(OWL_DEMO_IDLE, OWL_CMD_GEOM) == 1);
    assert(OwlDemoIsCommandAllowed(OWL_DEMO_IDLE, OWL_CMD_START) == 1);
    assert(OwlDemoIsCommandAllowed(OWL_DEMO_IDLE, OWL_CMD_SQUARE) == 1);

    OwlDemoMode busy_modes[2] = { OWL_DEMO_GRID_SCAN, OWL_DEMO_SQUARE };
    for (int i = 0; i < 2; ++i) {
        OwlDemoMode m = busy_modes[i];
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_HELP) == 1);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_STATUS) == 1);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_PING) == 1);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_STOP) == 1);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_CAL_DEFAULT) == 0);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_ARM) == 0);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_FLIP) == 0);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_GEOM) == 0);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_CORNERS) == 0);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_START) == 0);
        assert(OwlDemoIsCommandAllowed(m, OWL_CMD_SQUARE) == 0);
    }

    /* 2. Serial line char validation rejects NUL and control bytes. */
    assert(OwlDemoLineCharValid(0x00) == 0);
    assert(OwlDemoLineCharValid(0x07) == 0);
    assert(OwlDemoLineCharValid(0x1B) == 0);
    assert(OwlDemoLineCharValid(0x7F) == 0);
    assert(OwlDemoLineCharValid(0x80) == 0);
    assert(OwlDemoLineCharValid('A') == 1);
    assert(OwlDemoLineCharValid('\t') == 1);
    assert(OwlDemoLineCharValid('\r') == 1);
    assert(OwlDemoLineCharValid('\n') == 1);

    /* 3. Strict U32 range checks. */
    uint32_t v = 0;
    assert(OwlDemoParseU32Range("5", 1, 5, &v) == 0 && v == 5);
    assert(OwlDemoParseU32Range("0", 1, 5, &v) != 0);
    assert(OwlDemoParseU32Range("6", 1, 5, &v) != 0);
    assert(OwlDemoParseU32Range("-1", 1, 5, &v) != 0);
    assert(OwlDemoParseU32Range("258", 2, 12, &v) != 0);
    assert(OwlDemoParseU32Range("2x", 1, 5, &v) != 0);

    /* 4. Strict GEOM parsing (rejects narrowing, NaN, Inf, inverted y). */
    OwlGroundGeom g = {0};
    OwlGroundGeomDefault(&g);
    assert(OwlDemoParseGeomArgs("75", "40", "160", "65", "105", "6", "6", &g) == 0);
    assert(g.height_mm == 750 && g.y_near_mm == 400 && g.y_far_mm == 1600);
    assert(g.x_half_mm == 650 && g.tilt_ref_cdeg == 10500 && g.rows == 6 && g.cols == 6);

    assert(OwlDemoParseGeomArgs("75", "40", "160", "65", "105", "258", "6", &g) != 0);
    assert(OwlDemoParseGeomArgs("75", "160", "40", "65", "105", "6", "6", &g) != 0);
    assert(OwlDemoParseGeomArgs("nan", "40", "160", "65", "105", "6", "6", &g) != 0);
    assert(OwlDemoParseGeomArgs("inf", "40", "160", "65", "105", "6", "6", &g) != 0);
    assert(OwlDemoParseGeomArgs("999999999", "40", "160", "65", "105", "6", "6", &g) != 0);

    /* 5. Watchdog wrap-around. */
    assert(OwlDemoWatchdogExpired(1000u, 0u, 5000u) == 0);
    assert(OwlDemoWatchdogExpired(5000u, 0u, 5000u) == 1);
    assert(OwlDemoWatchdogExpired(100u, 0xFFFFF000u, 5000u) == 0);
    assert(OwlDemoWatchdogExpired(1000u, 0xFFFFF000u, 5000u) == 1);
    assert(OwlDemoWatchdogExpired(99999u, 0u, 0u) == 0);

    puts("Demo guard: OK");
    return 0;
}

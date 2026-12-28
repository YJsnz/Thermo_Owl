#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gimbal_cli.h"
#include "gimbal_controller.h"

static OwlGimbalCalibration MakeValidCal(uint8_t clearance_verified)
{
    OwlGimbalCalibration cal;
    memset(&cal, 0, sizeof(cal));
    cal.cal_id = 7u;
    cal.pan.min_cdeg = -3000;
    cal.pan.max_cdeg = 3000;
    cal.pan.center_us = 1500;
    cal.pan.min_us = 1000;
    cal.pan.max_us = 2000;
    cal.pan.us_per_100deg = 1000;
    cal.pan.direction = 1;

    cal.tilt.min_cdeg = -2000;
    cal.tilt.max_cdeg = 2000;
    cal.tilt.center_us = 1500;
    cal.tilt.min_us = 1000;
    cal.tilt.max_us = 2000;
    cal.tilt.us_per_100deg = 1000;
    cal.tilt.direction = -1;

    cal.max_speed_cdeg_s = 9000;
    cal.max_accel_cdeg_s2 = 18000;
    cal.update_period_ms = 20;
    cal.default_settle_ms = 250;
    cal.watchdog_timeout_ms = 5000;
    cal.clearance_verified = clearance_verified;
    return cal;
}

static int SendCliLine(OwlGimbalCli *cli, OwlGimbalController *ctrl,
                       const char *line, uint32_t now_ms,
                       char *reply, size_t cap)
{
    int got = 0;
    reply[0] = '\0';
    for (size_t i = 0; line[i] != '\0'; ++i) {
        if (OwlGimbalCliFeed(cli, ctrl, line[i], now_ms, reply, cap)) got = 1;
    }
    if (OwlGimbalCliFeed(cli, ctrl, '\n', now_ms, reply, cap)) got = 1;
    return got;
}

static void TestController(void)
{
    OwlGimbalController ctrl;
    OwlGimbalCalibration cal = MakeValidCal(1);
    OwlGimbalSettled settled = {0};

    /* 1. Boot unconfigured: disarmed, PWM off, position unknown. */
    OwlGimbalInit(&ctrl, 0);
    assert(ctrl.mode == OWL_GIMBAL_MODE_UNCONFIGURED);
    assert(!ctrl.calibrated && !ctrl.armed && !ctrl.pwm_enabled && !ctrl.position_known);
    OwlGimbalMoveCmd cmd = {1, 1, 10, 1, 7, 1000, 500, 0};
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 0) == OWL_GIMBAL_ERR_UNCALIBRATED);

    /* 2. P1-3: BENCH_REF rejects real scans (scan_id != 0), allows armed step (scan_id == 0). */
    OwlGimbalCalibration bench = MakeValidCal(0);
    assert(OwlGimbalSetCalibration(&ctrl, &bench, 0) == OWL_GIMBAL_ERR_INVALID_ARG);
    assert(OwlGimbalSetBenchConfig(&ctrl, &bench, 0) == OWL_GIMBAL_OK);
    assert(ctrl.mode == OWL_GIMBAL_MODE_BENCH_REF && !ctrl.calibrated && !ctrl.armed);
    assert(OwlGimbalBeginSession(&ctrl, 1, 0) == OWL_GIMBAL_OK);
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 10) == OWL_GIMBAL_ERR_UNCALIBRATED);
    OwlGimbalMoveCmd step0 = {1, 1, 0, 0, 0, 200, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &step0, 10) == OWL_GIMBAL_OK);
    assert(ctrl.pwm_enabled);

    /* 3. Calibrated mode requires verified clearance and explicit re-arming. */
    assert(OwlGimbalSetCalibration(&ctrl, &cal, 20) == OWL_GIMBAL_OK);
    assert(ctrl.mode == OWL_GIMBAL_MODE_CALIBRATED && ctrl.calibrated);
    assert(!ctrl.armed && !ctrl.pwm_enabled && !ctrl.position_known);
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 30) == OWL_GIMBAL_ERR_NOT_ARMED);
    /* Re-using old session_id=1 must be rejected. */
    assert(OwlGimbalBeginSession(&ctrl, 1, 30) == OWL_GIMBAL_ERR_STALE_SESSION);
    assert(OwlGimbalBeginSession(&ctrl, 2, 30) == OWL_GIMBAL_OK);
    assert(ctrl.armed);

    /* 4. P1-1 regression: zero-distance MOVE -> SETTLED -> 6000ms without HB disables PWM & disarms. */
    OwlGimbalMoveCmd zero = {2, 1, 20, 1, 7, 0, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &zero, 100) == OWL_GIMBAL_OK);
    assert(OwlGimbalTick(&ctrl, 350, &settled) == 1);
    assert(ctrl.state == OWL_GIMBAL_STATE_SETTLED && ctrl.pwm_enabled && ctrl.position_known);
    assert(OwlGimbalTick(&ctrl, 6350, &settled) == 0);
    assert(ctrl.state == OWL_GIMBAL_STATE_FAULT_TIMEOUT);
    assert(!ctrl.pwm_enabled && !ctrl.armed && !ctrl.position_known);
    /* Heartbeat alone must not re-arm or restore PWM. */
    OwlGimbalHeartbeat(&ctrl, 6400);
    assert(ctrl.state == OWL_GIMBAL_STATE_FAULT_TIMEOUT && !ctrl.pwm_enabled && !ctrl.armed);

    /* 5. P1-2 regression: strict monotonic seq rejects interleaved replay. */
    assert(OwlGimbalBeginSession(&ctrl, 3, 6500) == OWL_GIMBAL_OK);
    OwlGimbalMoveCmd m1 = {3, 1, 21, 1, 7, 0, 0, 50};
    OwlGimbalMoveCmd m2 = {3, 2, 21, 2, 7, 0, 0, 50};
    OwlGimbalMoveCmd replay1 = {3, 1, 21, 3, 7, 0, 0, 50};
    assert(OwlGimbalCommandMove(&ctrl, &m1, 6510) == OWL_GIMBAL_OK);
    assert(OwlGimbalTick(&ctrl, 6560, &settled) == 1);
    assert(OwlGimbalCommandMove(&ctrl, &m2, 6570) == OWL_GIMBAL_OK);
    assert(OwlGimbalTick(&ctrl, 6620, &settled) == 1);
    assert(OwlGimbalCommandMove(&ctrl, &replay1, 6630) == OWL_GIMBAL_ERR_DUPLICATE);

    /* 6. P1-2 regression: consecutive STOP 10 then STOP 11 keeps BOTH scans cancelled. */
    OwlGimbalStop(&ctrl, 10, 6700);
    OwlGimbalStop(&ctrl, 11, 6710);
    assert(!ctrl.armed && !ctrl.pwm_enabled && !ctrl.position_known);
    assert(OwlGimbalBeginSession(&ctrl, 4, 6720) == OWL_GIMBAL_OK);
    OwlGimbalMoveCmd late10 = {4, 1, 10, 1, 7, 500, 0, 0};
    OwlGimbalMoveCmd late11 = {4, 2, 11, 1, 7, 500, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &late10, 6730) == OWL_GIMBAL_ERR_CANCELLED);
    assert(OwlGimbalCommandMove(&ctrl, &late11, 6730) == OWL_GIMBAL_ERR_CANCELLED);

    /* Cancel history overflow (> 16 STOPs) still blocks oldest scan_id via floor. */
    for (uint32_t s = 100; s < 120; ++s) {
        OwlGimbalStop(&ctrl, s, 6800 + s);
    }
    assert(OwlGimbalBeginSession(&ctrl, 5, 7000) == OWL_GIMBAL_OK);
    OwlGimbalMoveCmd late100 = {5, 1, 100, 1, 7, 0, 0, 0};
    OwlGimbalMoveCmd late119 = {5, 2, 119, 1, 7, 0, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &late100, 7010) == OWL_GIMBAL_ERR_CANCELLED);
    assert(OwlGimbalCommandMove(&ctrl, &late119, 7010) == OWL_GIMBAL_ERR_CANCELLED);

    /* 7. Limits, cal_id mismatch, synchronized cubic trajectory, wrap-around. */
    OwlGimbalMoveCmd bad_cal = {5, 10, 200, 1, 99, 0, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &bad_cal, 7020) == OWL_GIMBAL_ERR_CAL_MISMATCH);
    OwlGimbalMoveCmd oob = {5, 11, 200, 1, 7, 3001, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &oob, 7020) == OWL_GIMBAL_ERR_OUT_OF_LIMITS);

    uint32_t wrap = UINT32_MAX - 100u;
    OwlGimbalMoveCmd mv = {5, 12, 200, 1, 7, 2000, 1000, 100};
    assert(OwlGimbalCommandMove(&ctrl, &mv, wrap) == OWL_GIMBAL_OK);
    assert(ctrl.move_duration_ms % cal.update_period_ms == 0);
    assert(ctrl.move_duration_ms >= 820);
    uint32_t now = wrap;
    int got_settled = 0;
    for (int i = 0; i < 100; ++i) {
        now += 20u;
        OwlGimbalHeartbeat(&ctrl, now);
        if (OwlGimbalTick(&ctrl, now, &settled)) {
            got_settled = 1;
            break;
        }
    }
    assert(got_settled && ctrl.pan_us == 1700 && ctrl.tilt_us == 1400);
}

static void TestCli(void)
{
    OwlGimbalController ctrl;
    OwlGimbalCli cli;
    char reply[192];

    OwlGimbalInit(&ctrl, 0);
    OwlGimbalCliInit(&cli);

    /* Non-numeric, trailing garbage, NaN, Inf, missing/extra args are rejected. */
    assert(SendCliLine(&cli, &ctrl, "BENCH abc 30 -20 20", 1, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR ", 4) == 0);
    assert(SendCliLine(&cli, &ctrl, "BENCH -30 30deg -20 20", 1, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR ", 4) == 0);
    assert(SendCliLine(&cli, &ctrl, "BENCH nan 30 -20 20", 1, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR ", 4) == 0);
    assert(SendCliLine(&cli, &ctrl, "BENCH -30 inf -20 20", 1, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR ", 4) == 0);
    assert(SendCliLine(&cli, &ctrl, "STATUS extra", 1, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR ", 4) == 0);
    assert(ctrl.mode == OWL_GIMBAL_MODE_UNCONFIGURED);

    /* Overlong line (> 127 bytes) must return ERR OVERFLOW and not execute prefix. */
    char long_line[160];
    memset(long_line, 'A', sizeof(long_line) - 1);
    long_line[sizeof(long_line) - 1] = '\0';
    memcpy(long_line, "ARM 99 ", 7);
    assert(SendCliLine(&cli, &ctrl, long_line, 2, reply, sizeof(reply)));
    assert(strcmp(reply, "ERR OVERFLOW") == 0);
    assert(!ctrl.armed);

    /* CAL without VERIFIED must be rejected. */
    assert(SendCliLine(&cli, &ctrl, "CAL 7 -30 30 1500 1 -20 20 1500 -1 NO", 3, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR ", 4) == 0);
    assert(!ctrl.calibrated);

    /* Valid CAL VERIFIED + ARM + MOVE recovers cleanly after overflow/errors. */
    assert(SendCliLine(&cli, &ctrl, "CAL 7 -30 30 1500 1 -20 20 1500 -1 VERIFIED", 4, reply, sizeof(reply)));
    assert(strncmp(reply, "OK CAL", 6) == 0 && ctrl.calibrated && !ctrl.armed);
    assert(SendCliLine(&cli, &ctrl, "ARM 1", 5, reply, sizeof(reply)));
    assert(strncmp(reply, "OK ARM", 6) == 0 && ctrl.armed);
    assert(SendCliLine(&cli, &ctrl, "STEP pan 6.0", 6, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR STEP", 8) == 0);
    assert(SendCliLine(&cli, &ctrl, "STEP pan 2.5", 7, reply, sizeof(reply)));
    assert(strncmp(reply, "OK STEP", 7) == 0 && ctrl.pwm_enabled);
}

int main(void)
{
    TestController();
    TestCli();
    puts("Gimbal controller & CLI: OK");
    return 0;
}

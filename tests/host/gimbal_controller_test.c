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

static int SendCliBytes(OwlGimbalCli *cli, OwlGimbalController *ctrl,
                        const char *data, size_t len, uint32_t now_ms,
                        char *reply, size_t cap)
{
    int got = 0;
    reply[0] = '\0';
    for (size_t i = 0; i < len; ++i) {
        if (OwlGimbalCliFeed(cli, ctrl, data[i], now_ms, reply, cap)) got = 1;
    }
    return got;
}

static int SendCliLine(OwlGimbalCli *cli, OwlGimbalController *ctrl,
                       const char *line, uint32_t now_ms,
                       char *reply, size_t cap)
{
    int got = SendCliBytes(cli, ctrl, line, strlen(line), now_ms, reply, cap);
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

    /* 2. BENCH_REF rejects real scans AND enforces <= 5 deg step at controller boundary. */
    OwlGimbalCalibration bench = MakeValidCal(0);
    assert(OwlGimbalSetCalibration(&ctrl, &bench, 0) == OWL_GIMBAL_ERR_INVALID_ARG);
    assert(OwlGimbalSetBenchConfig(&ctrl, &bench, 0) == OWL_GIMBAL_OK);
    assert(ctrl.mode == OWL_GIMBAL_MODE_BENCH_REF && !ctrl.calibrated && !ctrl.armed);
    assert(OwlGimbalBeginSession(&ctrl, 1, 0) == OWL_GIMBAL_OK);
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 10) == OWL_GIMBAL_ERR_UNCALIBRATED);
    OwlGimbalMoveCmd big_bench = {1, 1, 0, 0, 0, 3000, 2000, 0};
    assert(OwlGimbalCommandMove(&ctrl, &big_bench, 10) == OWL_GIMBAL_ERR_OUT_OF_LIMITS);
    OwlGimbalMoveCmd step0 = {1, 1, 0, 0, 0, 500, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &step0, 10) == OWL_GIMBAL_OK);
    assert(ctrl.pwm_enabled);

    /* 3. Calibrated mode requires verified clearance and explicit re-arming. */
    assert(OwlGimbalSetCalibration(&ctrl, &cal, 20) == OWL_GIMBAL_OK);
    assert(ctrl.mode == OWL_GIMBAL_MODE_CALIBRATED && ctrl.calibrated);
    assert(!ctrl.armed && !ctrl.pwm_enabled && !ctrl.position_known);
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 30) == OWL_GIMBAL_ERR_NOT_ARMED);
    assert(OwlGimbalBeginSession(&ctrl, 1, 30) == OWL_GIMBAL_ERR_STALE_SESSION);
    assert(OwlGimbalBeginSession(&ctrl, 2, 30) == OWL_GIMBAL_OK);
    assert(ctrl.armed);

    /* 4. Zero-distance MOVE -> SETTLED -> 6000ms without HB disables PWM & disarms. */
    OwlGimbalMoveCmd zero = {2, 1, 20, 1, 7, 0, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &zero, 100) == OWL_GIMBAL_OK);
    assert(OwlGimbalTick(&ctrl, 350, &settled) == 1);
    assert(ctrl.state == OWL_GIMBAL_STATE_SETTLED && ctrl.pwm_enabled && ctrl.position_known);
    /* In-flight / active-PWM BeginSession must be rejected with BUSY. */
    assert(OwlGimbalBeginSession(&ctrl, 3, 360) == OWL_GIMBAL_ERR_BUSY);
    assert(ctrl.state == OWL_GIMBAL_STATE_SETTLED && ctrl.pwm_enabled && ctrl.active_session_id == 2);
    assert(OwlGimbalTick(&ctrl, 6350, &settled) == 0);
    assert(ctrl.state == OWL_GIMBAL_STATE_FAULT_TIMEOUT);
    assert(!ctrl.pwm_enabled && !ctrl.armed && !ctrl.position_known);
    OwlGimbalHeartbeat(&ctrl, 6400);
    assert(ctrl.state == OWL_GIMBAL_STATE_FAULT_TIMEOUT && !ctrl.pwm_enabled && !ctrl.armed);

    /* 5. Strict monotonic seq rejects interleaved replay. */
    assert(OwlGimbalBeginSession(&ctrl, 3, 6500) == OWL_GIMBAL_OK);
    OwlGimbalMoveCmd m1 = {3, 1, 21, 1, 7, 0, 0, 50};
    OwlGimbalMoveCmd m2 = {3, 2, 21, 2, 7, 0, 0, 50};
    OwlGimbalMoveCmd replay1 = {3, 1, 21, 3, 7, 0, 0, 50};
    assert(OwlGimbalCommandMove(&ctrl, &m1, 6510) == OWL_GIMBAL_OK);
    assert(OwlGimbalTick(&ctrl, 6560, &settled) == 1);
    assert(OwlGimbalCommandMove(&ctrl, &m2, 6570) == OWL_GIMBAL_OK);
    assert(OwlGimbalTick(&ctrl, 6620, &settled) == 1);
    assert(OwlGimbalCommandMove(&ctrl, &replay1, 6630) == OWL_GIMBAL_ERR_DUPLICATE);

    /* 6. Consecutive STOPs and cancel history overflow (>16) keep older scans blocked. */
    OwlGimbalStop(&ctrl, 10, 6700);
    OwlGimbalStop(&ctrl, 11, 6710);
    assert(!ctrl.armed && !ctrl.pwm_enabled && !ctrl.position_known);
    assert(OwlGimbalBeginSession(&ctrl, 4, 6720) == OWL_GIMBAL_OK);
    OwlGimbalMoveCmd late10 = {4, 1, 10, 1, 7, 500, 0, 0};
    OwlGimbalMoveCmd late11 = {4, 2, 11, 1, 7, 500, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &late10, 6730) == OWL_GIMBAL_ERR_CANCELLED);
    assert(OwlGimbalCommandMove(&ctrl, &late11, 6730) == OWL_GIMBAL_ERR_CANCELLED);
    for (uint32_t s = 100; s < 120; ++s) {
        OwlGimbalStop(&ctrl, s, 6800 + s);
    }
    assert(OwlGimbalBeginSession(&ctrl, 5, 7000) == OWL_GIMBAL_OK);
    OwlGimbalMoveCmd late100 = {5, 1, 100, 1, 7, 0, 0, 0};
    OwlGimbalMoveCmd late119 = {5, 2, 119, 1, 7, 0, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &late100, 7010) == OWL_GIMBAL_ERR_CANCELLED);
    assert(OwlGimbalCommandMove(&ctrl, &late119, 7010) == OWL_GIMBAL_ERR_CANCELLED);

    /* 7. Limits, cal_id mismatch, synchronized cubic midpoint, BUSY, in-flight ARM, long stall. */
    OwlGimbalMoveCmd bad_cal = {5, 10, 200, 1, 99, 0, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &bad_cal, 7020) == OWL_GIMBAL_ERR_CAL_MISMATCH);
    OwlGimbalMoveCmd oob = {5, 11, 200, 1, 7, 3001, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &oob, 7020) == OWL_GIMBAL_ERR_OUT_OF_LIMITS);

    uint32_t wrap = UINT32_MAX - 100u;
    OwlGimbalMoveCmd mv = {5, 12, 200, 1, 7, 2000, 1000, 100};
    assert(OwlGimbalCommandMove(&ctrl, &mv, wrap) == OWL_GIMBAL_OK);
    assert(ctrl.move_duration_ms % cal.update_period_ms == 0);
    assert(ctrl.move_duration_ms >= 820);

    /* In-flight concurrent MOVE and ARM must both return BUSY without clearing active_scan_id. */
    OwlGimbalMoveCmd concurrent = {5, 13, 200, 2, 7, 0, 0, 100};
    assert(OwlGimbalCommandMove(&ctrl, &concurrent, wrap + 20u) == OWL_GIMBAL_ERR_BUSY);
    assert(OwlGimbalBeginSession(&ctrl, 6, wrap + 20u) == OWL_GIMBAL_ERR_BUSY);
    assert(ctrl.state == OWL_GIMBAL_STATE_MOVING && ctrl.pwm_enabled && ctrl.active_scan_id == 200);

    /* Cubic midpoint symmetry: f(0.5) = 0.5. */
    uint32_t now = wrap;
    for (uint32_t e = 20u; e <= ctrl.move_duration_ms / 2u; e += 20u) {
        now = wrap + e;
        OwlGimbalHeartbeat(&ctrl, now);
        assert(OwlGimbalTick(&ctrl, now, &settled) == 0);
    }
    assert(abs(ctrl.current_pan_cdeg - 1000) <= 50);
    assert(abs(ctrl.current_tilt_cdeg - 500) <= 25);

    /* Long stall (500ms) replans from last commanded position without jumping. */
    int32_t before_stall = ctrl.current_pan_cdeg;
    now += 500u;
    OwlGimbalHeartbeat(&ctrl, now);
    assert(OwlGimbalTick(&ctrl, now, &settled) == 0);
    assert(ctrl.current_pan_cdeg == before_stall);

    /* Finish trajectory and settle across uint32_t wrap-around. */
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

    /* Non-numeric, trailing garbage, NaN, Inf, extra args rejected. */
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

    /* Embedded NUL must return ERR BAD_CHAR and never execute prefix. */
    const char nul_cmd[] = "ARM 9\0extra\n";
    assert(SendCliBytes(&cli, &ctrl, nul_cmd, sizeof(nul_cmd) - 1u, 2, reply, sizeof(reply)));
    assert(strcmp(reply, "ERR BAD_CHAR") == 0);
    assert(!ctrl.armed);

    /* Overlong line (>127 bytes) must return ERR OVERFLOW and not execute prefix. */
    char long_line[160];
    memset(long_line, 'A', sizeof(long_line) - 1);
    long_line[sizeof(long_line) - 1] = '\0';
    memcpy(long_line, "ARM 99 ", 7);
    assert(SendCliLine(&cli, &ctrl, long_line, 2, reply, sizeof(reply)));
    assert(strcmp(reply, "ERR OVERFLOW") == 0);
    assert(!ctrl.armed);

    /* BENCH_REF rejects MOVE via CLI. */
    assert(SendCliLine(&cli, &ctrl, "BENCH -30 30 -20 20", 3, reply, sizeof(reply)));
    assert(strncmp(reply, "OK BENCH", 8) == 0);
    assert(SendCliLine(&cli, &ctrl, "ARM 1", 4, reply, sizeof(reply)));
    assert(strncmp(reply, "OK ARM", 6) == 0);
    assert(SendCliLine(&cli, &ctrl, "MOVE 1 1 0 0 1 10 10", 5, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR MOVE", 8) == 0);

    /* CAL without VERIFIED rejected; valid CAL + ARM + MOVE carries explicit session/cal IDs. */
    assert(SendCliLine(&cli, &ctrl, "CAL 7 -30 30 1500 1 -20 20 1500 -1 NO", 6, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR ", 4) == 0);
    assert(SendCliLine(&cli, &ctrl, "CAL 7 -30 30 1500 1 -20 20 1500 -1 VERIFIED", 7, reply, sizeof(reply)));
    assert(strncmp(reply, "OK CAL", 6) == 0 && ctrl.calibrated && !ctrl.armed);
    assert(SendCliLine(&cli, &ctrl, "ARM 2", 8, reply, sizeof(reply)));
    assert(strncmp(reply, "OK ARM", 6) == 0);
    assert(SendCliLine(&cli, &ctrl, "MOVE 2 7 30 1 1 5.0 0.0", 9, reply, sizeof(reply)));
    assert(strncmp(reply, "OK MOVE", 7) == 0);
    assert(SendCliLine(&cli, &ctrl, "STOP 30", 10, reply, sizeof(reply)));
    assert(strncmp(reply, "OK STOP", 7) == 0);
    assert(SendCliLine(&cli, &ctrl, "ARM 3", 11, reply, sizeof(reply)));
    assert(strncmp(reply, "OK ARM", 6) == 0);
    /* Replaying the exact MOVE command from session 2 must fail in session 3. */
    assert(SendCliLine(&cli, &ctrl, "MOVE 2 7 30 1 1 5.0 0.0", 12, reply, sizeof(reply)));
    assert(strncmp(reply, "ERR MOVE code=-9", 16) == 0);
}

int main(void)
{
    TestController();
    TestCli();
    puts("Gimbal controller & CLI: OK");
    return 0;
}

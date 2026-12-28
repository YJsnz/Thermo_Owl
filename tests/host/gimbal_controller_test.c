#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "gimbal_controller.h"

static OwlGimbalCalibration MakeValidCal(void)
{
    OwlGimbalCalibration cal;
    cal.cal_id = 7u;
    cal.pan.min_cdeg = -3000;
    cal.pan.max_cdeg = 3000;
    cal.pan.center_us = 1500;
    cal.pan.min_us = 1000;
    cal.pan.max_us = 2000;
    cal.pan.us_per_100deg = 1000; /* 10 us/deg */
    cal.pan.direction = 1;

    cal.tilt.min_cdeg = -2000;
    cal.tilt.max_cdeg = 2000;
    cal.tilt.center_us = 1500;
    cal.tilt.min_us = 1000;
    cal.tilt.max_us = 2000;
    cal.tilt.us_per_100deg = 1000;
    cal.tilt.direction = -1;

    cal.max_speed_cdeg_s = 9000;   /* 90 deg/s */
    cal.max_accel_cdeg_s2 = 18000; /* 180 deg/s^2 */
    cal.update_period_ms = 20;
    cal.default_settle_ms = 250;
    cal.watchdog_timeout_ms = 5000;
    return cal;
}

int main(void)
{
    OwlGimbalController ctrl;
    OwlGimbalCalibration cal = MakeValidCal();
    OwlGimbalSettled settled = {0};

    /* 1. Uncalibrated boot rejects MOVE and keeps PWM disabled. */
    OwlGimbalInit(&ctrl, 0);
    assert(!ctrl.calibrated && !ctrl.pwm_enabled);
    OwlGimbalMoveCmd cmd = {1, 1, 10, 1, 7, 1000, 500, 0};
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 0) == OWL_GIMBAL_ERR_UNCALIBRATED);
    assert(!ctrl.pwm_enabled);

    /* 2. Invalid calibrations are rejected without changing state. */
    OwlGimbalCalibration bad = cal;
    bad.cal_id = 0;
    assert(OwlGimbalSetCalibration(&ctrl, &bad, 0) == OWL_GIMBAL_ERR_INVALID_ARG);
    bad = cal;
    bad.pan.min_us = 400; /* below hard guard 500 */
    assert(OwlGimbalSetCalibration(&ctrl, &bad, 0) == OWL_GIMBAL_ERR_INVALID_ARG);
    bad = cal;
    bad.pan.min_cdeg = 2000;
    bad.pan.max_cdeg = 1000;
    assert(OwlGimbalSetCalibration(&ctrl, &bad, 0) == OWL_GIMBAL_ERR_INVALID_ARG);
    bad = cal;
    bad.max_speed_cdeg_s = 0;
    assert(OwlGimbalSetCalibration(&ctrl, &bad, 0) == OWL_GIMBAL_ERR_INVALID_ARG);
    assert(!ctrl.calibrated);

    /* 3. Valid calibration still keeps PWM off until MOVE. */
    assert(OwlGimbalSetCalibration(&ctrl, &cal, 0) == OWL_GIMBAL_OK);
    assert(ctrl.calibrated && !ctrl.pwm_enabled);

    /* 4. cal_id mismatch and out-of-limits targets are rejected. */
    cmd.cal_id = 99;
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 10) == OWL_GIMBAL_ERR_CAL_MISMATCH);
    cmd.cal_id = 7;
    cmd.target_pan_cdeg = 3001;
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 10) == OWL_GIMBAL_ERR_OUT_OF_LIMITS);
    cmd.target_pan_cdeg = 2000;
    cmd.target_tilt_cdeg = -2500;
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 10) == OWL_GIMBAL_ERR_OUT_OF_LIMITS);
    assert(!ctrl.pwm_enabled);

    /* 5. Synchronized cubic trajectory, midpoint symmetry, and settle timing. */
    cmd.target_pan_cdeg = 2000;  /* +20 deg -> 1700 us */
    cmd.target_tilt_cdeg = 1000; /* +10 deg, dir=-1 -> 1400 us */
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 100) == OWL_GIMBAL_OK);
    assert(ctrl.pwm_enabled && ctrl.state == OWL_GIMBAL_STATE_MOVING);
    assert(ctrl.move_duration_ms % cal.update_period_ms == 0);
    assert(ctrl.move_duration_ms >= 820); /* sqrt(6*2000/18000) = 0.8165s -> 820ms */

    /* Busy rejects concurrent in-flight MOVE; duplicate rejects same (session, seq). */
    assert(OwlGimbalCommandMove(&ctrl, &cmd, 120) == OWL_GIMBAL_ERR_DUPLICATE);
    OwlGimbalMoveCmd cmd2 = cmd;
    cmd2.seq = 2;
    assert(OwlGimbalCommandMove(&ctrl, &cmd2, 120) == OWL_GIMBAL_ERR_BUSY);

    /* Halfway through trajectory: cubic f(0.5) = 0.5 exactly. */
    uint32_t t = 100;
    while (t < 100 + ctrl.move_duration_ms / 2) {
        t += 20;
        assert(OwlGimbalTick(&ctrl, t, &settled) == 0);
    }
    assert(abs(ctrl.current_pan_cdeg - 1000) <= 50);
    assert(abs(ctrl.current_tilt_cdeg - 500) <= 25);

    /* Complete trajectory and settle. */
    while (t < 100 + ctrl.move_duration_ms) {
        t += 20;
        assert(OwlGimbalTick(&ctrl, t, &settled) == 0);
    }
    assert(ctrl.state == OWL_GIMBAL_STATE_SETTLING);
    assert(ctrl.pan_us == 1700 && ctrl.tilt_us == 1400);

    /* Not yet settled before default_settle_ms (250 ms). */
    t += 200;
    assert(OwlGimbalTick(&ctrl, t, &settled) == 0);
    t += 50;
    assert(OwlGimbalTick(&ctrl, t, &settled) == 1);
    assert(ctrl.state == OWL_GIMBAL_STATE_SETTLED);
    assert(settled.scan_id == 10 && settled.point_id == 1 && settled.seq == 1);
    assert(settled.estimated_settled == 1);

    /* 6. Long stall replans from current position without jumping. */
    OwlGimbalMoveCmd cmd3 = {1, 3, 11, 1, 7, 0, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &cmd3, t) == OWL_GIMBAL_OK);
    t += 20;
    assert(OwlGimbalTick(&ctrl, t, &settled) == 0);
    int32_t before_stall = ctrl.current_pan_cdeg;
    t += 500; /* simulate 500ms stall */
    assert(OwlGimbalTick(&ctrl, t, &settled) == 0);
    assert(ctrl.current_pan_cdeg == before_stall);

    /* 7. STOP disables PWM, cancels scan_id, and blocks late MOVE for same scan_id. */
    OwlGimbalStop(&ctrl, 11, t);
    assert(ctrl.state == OWL_GIMBAL_STATE_STOPPED && !ctrl.pwm_enabled);
    OwlGimbalMoveCmd late = {1, 4, 11, 2, 7, 500, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &late, t + 20) == OWL_GIMBAL_ERR_CANCELLED);
    assert(!ctrl.pwm_enabled);

    /* 8. Watchdog timeout disables PWM and heartbeat does not auto-resume. */
    OwlGimbalMoveCmd cmd4 = {1, 5, 12, 1, 7, 1000, 0, 0};
    assert(OwlGimbalCommandMove(&ctrl, &cmd4, t + 40) == OWL_GIMBAL_OK);
    assert(OwlGimbalTick(&ctrl, t + 40 + 5000, &settled) == 0);
    assert(ctrl.state == OWL_GIMBAL_STATE_FAULT_TIMEOUT && !ctrl.pwm_enabled);
    OwlGimbalHeartbeat(&ctrl, t + 40 + 5100);
    assert(ctrl.state == OWL_GIMBAL_STATE_FAULT_TIMEOUT && !ctrl.pwm_enabled);

    /* 9. uint32_t wrap-around across UINT32_MAX. */
    uint32_t wrap_start = UINT32_MAX - 100u;
    OwlGimbalMoveCmd cmd5 = {1, 6, 13, 1, 7, 0, 0, 100};
    assert(OwlGimbalCommandMove(&ctrl, &cmd5, wrap_start) == OWL_GIMBAL_OK);
    uint32_t now = wrap_start;
    int got_settled = 0;
    for (int i = 0; i < 100; ++i) {
        now += 20u;
        OwlGimbalHeartbeat(&ctrl, now);
        if (OwlGimbalTick(&ctrl, now, &settled)) {
            got_settled = 1;
            break;
        }
    }
    assert(got_settled && settled.scan_id == 13 && settled.pan_cdeg == 0);

    puts("Gimbal controller: OK");
    return 0;
}

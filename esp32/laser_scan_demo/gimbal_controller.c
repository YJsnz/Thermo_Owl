#include "gimbal_controller.h"

#include <math.h>
#include <string.h>

static int64_t Abs64(int64_t v)
{
    return v < 0 ? -v : v;
}

static uint16_t ClampU16(uint16_t v, uint16_t lo, uint16_t hi)
{
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

static int IsScanCancelled(const OwlGimbalController *ctrl, uint32_t scan_id)
{
    if (scan_id == 0) return 0;
    if (scan_id <= ctrl->cancelled_scan_floor) return 1;
    for (uint8_t i = 0; i < ctrl->cancelled_count; ++i) {
        if (ctrl->cancelled_scans[i] == scan_id) return 1;
    }
    return 0;
}

static void RecordCancelledScan(OwlGimbalController *ctrl, uint32_t scan_id)
{
    if (scan_id == 0 || IsScanCancelled(ctrl, scan_id)) return;
    if (ctrl->cancelled_count < OWL_GIMBAL_CANCEL_HISTORY_CAP) {
        ctrl->cancelled_scans[ctrl->cancelled_count++] = scan_id;
        return;
    }
    /* History full: evict the smallest entry into cancelled_scan_floor so older scans stay blocked. */
    uint8_t min_idx = 0;
    for (uint8_t i = 1; i < ctrl->cancelled_count; ++i) {
        if (ctrl->cancelled_scans[i] < ctrl->cancelled_scans[min_idx]) {
            min_idx = i;
        }
    }
    if (ctrl->cancelled_scans[min_idx] > ctrl->cancelled_scan_floor) {
        ctrl->cancelled_scan_floor = ctrl->cancelled_scans[min_idx];
    }
    ctrl->cancelled_scans[min_idx] = scan_id;
}

int OwlGimbalAngleToPulse(const OwlAxisCalibration *axis, int32_t cdeg,
                          uint16_t *out_us)
{
    if (!axis || !out_us) return -1;
    if (cdeg < axis->min_cdeg || cdeg > axis->max_cdeg) return -1;
    if (axis->direction != 1 && axis->direction != -1) return -1;
    if (axis->us_per_100deg == 0) return -1;

    /* pulse_us = center_us + direction * cdeg * us_per_100deg / 10000 */
    int64_t delta = (int64_t)axis->direction * (int64_t)cdeg * (int64_t)axis->us_per_100deg;
    int64_t rounded = delta >= 0 ? (delta + 5000) / 10000 : (delta - 5000) / 10000;
    int64_t pulse = (int64_t)axis->center_us + rounded;

    if (pulse < (int64_t)axis->min_us || pulse > (int64_t)axis->max_us) return -1;
    if (pulse < (int64_t)OWL_GIMBAL_HARD_MIN_US || pulse > (int64_t)OWL_GIMBAL_HARD_MAX_US) return -1;

    *out_us = (uint16_t)pulse;
    return 0;
}

static int ValidateAxis(const OwlAxisCalibration *axis)
{
    uint16_t dummy = 0;
    if (!axis) return 0;
    if (axis->min_cdeg >= axis->max_cdeg) return 0;
    if (axis->min_us < OWL_GIMBAL_HARD_MIN_US || axis->max_us > OWL_GIMBAL_HARD_MAX_US) return 0;
    if (axis->min_us >= axis->max_us) return 0;
    if (axis->center_us < axis->min_us || axis->center_us > axis->max_us) return 0;
    if (axis->direction != 1 && axis->direction != -1) return 0;
    if (axis->us_per_100deg == 0) return 0;
    if (OwlGimbalAngleToPulse(axis, axis->min_cdeg, &dummy) != 0) return 0;
    if (OwlGimbalAngleToPulse(axis, axis->max_cdeg, &dummy) != 0) return 0;
    return 1;
}

static int ValidateCalibration(const OwlGimbalCalibration *cal)
{
    if (!cal) return 0;
    if (cal->cal_id == 0) return 0;
    if (cal->max_speed_cdeg_s == 0 || cal->max_accel_cdeg_s2 == 0) return 0;
    if (cal->update_period_ms == 0) return 0;
    if (!ValidateAxis(&cal->pan) || !ValidateAxis(&cal->tilt)) return 0;
    return 1;
}

static uint32_t PlanDurationMs(const OwlGimbalCalibration *cal,
                               int32_t d_pan, int32_t d_tilt)
{
    double max_t_s = 0.0;
    int64_t deltas[2] = { Abs64(d_pan), Abs64(d_tilt) };
    double vmax = (double)cal->max_speed_cdeg_s;
    double amax = (double)cal->max_accel_cdeg_s2;

    if (deltas[0] == 0 && deltas[1] == 0) {
        return 0u;
    }

    for (int i = 0; i < 2; ++i) {
        if (deltas[i] == 0) continue;
        double d = (double)deltas[i];
        double tv = 1.5 * d / vmax;
        double ta = sqrt(6.0 * d / amax);
        double t = tv > ta ? tv : ta;
        if (t > max_t_s) max_t_s = t;
    }

    uint32_t ms = (uint32_t)ceil(max_t_s * 1000.0);
    uint32_t period = cal->update_period_ms;
    uint32_t rem = ms % period;
    if (rem != 0) ms += period - rem;
    if (ms < period) ms = period;
    return ms;
}

static void UpdateOutputs(OwlGimbalController *ctrl)
{
    uint16_t p_us = ctrl->cal.pan.center_us;
    uint16_t t_us = ctrl->cal.tilt.center_us;
    if (OwlGimbalAngleToPulse(&ctrl->cal.pan, ctrl->current_pan_cdeg, &p_us) == 0) {
        ctrl->pan_us = ClampU16(p_us, ctrl->cal.pan.min_us, ctrl->cal.pan.max_us);
    }
    if (OwlGimbalAngleToPulse(&ctrl->cal.tilt, ctrl->current_tilt_cdeg, &t_us) == 0) {
        ctrl->tilt_us = ClampU16(t_us, ctrl->cal.tilt.min_us, ctrl->cal.tilt.max_us);
    }
}

static void ApplyConfigCommon(OwlGimbalController *ctrl,
                              const OwlGimbalCalibration *cal,
                              OwlGimbalMode mode,
                              uint32_t now_ms)
{
    ctrl->cal = *cal;
    ctrl->mode = mode;
    ctrl->calibrated = (uint8_t)(mode == OWL_GIMBAL_MODE_CALIBRATED);
    ctrl->armed = 0;
    ctrl->pwm_enabled = 0;
    /* Without an encoder, physical position is unknown until powered and commanded. */
    ctrl->position_known = 0;
    ctrl->state = OWL_GIMBAL_STATE_IDLE;
    ctrl->active_scan_id = 0;
    ctrl->active_point_id = 0;
    ctrl->active_seq = 0;
    ctrl->current_pan_cdeg = 0;
    if (ctrl->current_pan_cdeg < cal->pan.min_cdeg) ctrl->current_pan_cdeg = cal->pan.min_cdeg;
    if (ctrl->current_pan_cdeg > cal->pan.max_cdeg) ctrl->current_pan_cdeg = cal->pan.max_cdeg;
    ctrl->current_tilt_cdeg = 0;
    if (ctrl->current_tilt_cdeg < cal->tilt.min_cdeg) ctrl->current_tilt_cdeg = cal->tilt.min_cdeg;
    if (ctrl->current_tilt_cdeg > cal->tilt.max_cdeg) ctrl->current_tilt_cdeg = cal->tilt.max_cdeg;
    ctrl->start_pan_cdeg = ctrl->current_pan_cdeg;
    ctrl->start_tilt_cdeg = ctrl->current_tilt_cdeg;
    ctrl->target_pan_cdeg = ctrl->current_pan_cdeg;
    ctrl->target_tilt_cdeg = ctrl->current_tilt_cdeg;
    ctrl->pan_us = cal->pan.center_us;
    ctrl->tilt_us = cal->tilt.center_us;
    ctrl->last_tick_ms = now_ms;
    ctrl->last_heartbeat_ms = now_ms;
    UpdateOutputs(ctrl);
}

void OwlGimbalInit(OwlGimbalController *ctrl, uint32_t now_ms)
{
    if (!ctrl) return;
    memset(ctrl, 0, sizeof(*ctrl));
    ctrl->mode = OWL_GIMBAL_MODE_UNCONFIGURED;
    ctrl->state = OWL_GIMBAL_STATE_IDLE;
    ctrl->last_tick_ms = now_ms;
    ctrl->last_heartbeat_ms = now_ms;
}

OwlGimbalStatus OwlGimbalSetBenchConfig(OwlGimbalController *ctrl,
                                        const OwlGimbalCalibration *ref,
                                        uint32_t now_ms)
{
    if (!ctrl || !ValidateCalibration(ref)) return OWL_GIMBAL_ERR_INVALID_ARG;
    ApplyConfigCommon(ctrl, ref, OWL_GIMBAL_MODE_BENCH_REF, now_ms);
    return OWL_GIMBAL_OK;
}

OwlGimbalStatus OwlGimbalSetCalibration(OwlGimbalController *ctrl,
                                        const OwlGimbalCalibration *cal,
                                        uint32_t now_ms)
{
    if (!ctrl || !ValidateCalibration(cal) || !cal->clearance_verified) {
        return OWL_GIMBAL_ERR_INVALID_ARG;
    }
    ApplyConfigCommon(ctrl, cal, OWL_GIMBAL_MODE_CALIBRATED, now_ms);
    return OWL_GIMBAL_OK;
}

OwlGimbalStatus OwlGimbalBeginSession(OwlGimbalController *ctrl,
                                      uint32_t session_id,
                                      uint32_t now_ms)
{
    if (!ctrl) return OWL_GIMBAL_ERR_INVALID_ARG;
    if (ctrl->mode == OWL_GIMBAL_MODE_UNCONFIGURED) return OWL_GIMBAL_ERR_UNCALIBRATED;
    if (ctrl->state == OWL_GIMBAL_STATE_MOVING ||
        ctrl->state == OWL_GIMBAL_STATE_SETTLING ||
        ctrl->pwm_enabled) {
        return OWL_GIMBAL_ERR_BUSY;
    }
    if (session_id == 0 || session_id <= ctrl->active_session_id) {
        return OWL_GIMBAL_ERR_STALE_SESSION;
    }
    ctrl->active_session_id = session_id;
    ctrl->has_seq = 0;
    ctrl->max_seq = 0;
    ctrl->armed = 1;
    ctrl->state = OWL_GIMBAL_STATE_IDLE;
    ctrl->active_scan_id = 0;
    ctrl->active_point_id = 0;
    ctrl->active_seq = 0;
    ctrl->last_heartbeat_ms = now_ms;
    ctrl->last_tick_ms = now_ms;
    return OWL_GIMBAL_OK;
}

OwlGimbalStatus OwlGimbalCommandMove(OwlGimbalController *ctrl,
                                     const OwlGimbalMoveCmd *cmd,
                                     uint32_t now_ms)
{
    uint16_t check_pan = 0, check_tilt = 0;
    if (!ctrl || !cmd) return OWL_GIMBAL_ERR_INVALID_ARG;
    if (ctrl->mode == OWL_GIMBAL_MODE_UNCONFIGURED) return OWL_GIMBAL_ERR_UNCALIBRATED;
    if (cmd->scan_id != 0 && ctrl->mode != OWL_GIMBAL_MODE_CALIBRATED) {
        return OWL_GIMBAL_ERR_UNCALIBRATED;
    }
    if (!ctrl->armed) return OWL_GIMBAL_ERR_NOT_ARMED;
    if (cmd->session_id != ctrl->active_session_id) return OWL_GIMBAL_ERR_STALE_SESSION;

    if (ctrl->has_seq && cmd->seq <= ctrl->max_seq) {
        return OWL_GIMBAL_ERR_DUPLICATE;
    }

    if (cmd->scan_id != 0 && IsScanCancelled(ctrl, cmd->scan_id)) {
        return OWL_GIMBAL_ERR_CANCELLED;
    }

    if (ctrl->mode == OWL_GIMBAL_MODE_CALIBRATED && cmd->cal_id != ctrl->cal.cal_id) {
        return OWL_GIMBAL_ERR_CAL_MISMATCH;
    }

    if (ctrl->state == OWL_GIMBAL_STATE_MOVING ||
        ctrl->state == OWL_GIMBAL_STATE_SETTLING) {
        return OWL_GIMBAL_ERR_BUSY;
    }

    if (OwlGimbalAngleToPulse(&ctrl->cal.pan, cmd->target_pan_cdeg, &check_pan) != 0 ||
        OwlGimbalAngleToPulse(&ctrl->cal.tilt, cmd->target_tilt_cdeg, &check_tilt) != 0) {
        return OWL_GIMBAL_ERR_OUT_OF_LIMITS;
    }

    if (ctrl->mode == OWL_GIMBAL_MODE_BENCH_REF) {
        if (Abs64((int64_t)cmd->target_pan_cdeg - (int64_t)ctrl->current_pan_cdeg) >
                OWL_GIMBAL_BENCH_MAX_STEP_CDEG ||
            Abs64((int64_t)cmd->target_tilt_cdeg - (int64_t)ctrl->current_tilt_cdeg) >
                OWL_GIMBAL_BENCH_MAX_STEP_CDEG) {
            return OWL_GIMBAL_ERR_OUT_OF_LIMITS;
        }
    }

    ctrl->has_seq = 1;
    ctrl->max_seq = cmd->seq;

    ctrl->active_scan_id = cmd->scan_id;
    ctrl->active_point_id = cmd->point_id;
    ctrl->active_seq = cmd->seq;

    ctrl->start_pan_cdeg = ctrl->current_pan_cdeg;
    ctrl->start_tilt_cdeg = ctrl->current_tilt_cdeg;
    ctrl->target_pan_cdeg = cmd->target_pan_cdeg;
    ctrl->target_tilt_cdeg = cmd->target_tilt_cdeg;
    ctrl->move_duration_ms = PlanDurationMs(
        &ctrl->cal,
        ctrl->target_pan_cdeg - ctrl->start_pan_cdeg,
        ctrl->target_tilt_cdeg - ctrl->start_tilt_cdeg);
    ctrl->settle_duration_ms = cmd->settle_ms ? cmd->settle_ms : ctrl->cal.default_settle_ms;
    ctrl->move_start_ms = now_ms;
    ctrl->last_tick_ms = now_ms;
    ctrl->last_heartbeat_ms = now_ms;
    ctrl->pwm_enabled = 1;

    if (ctrl->move_duration_ms == 0) {
        ctrl->current_pan_cdeg = ctrl->target_pan_cdeg;
        ctrl->current_tilt_cdeg = ctrl->target_tilt_cdeg;
        ctrl->settle_start_ms = now_ms;
        ctrl->state = OWL_GIMBAL_STATE_SETTLING;
    } else {
        ctrl->state = OWL_GIMBAL_STATE_MOVING;
    }

    UpdateOutputs(ctrl);
    return OWL_GIMBAL_OK;
}

int OwlGimbalTick(OwlGimbalController *ctrl, uint32_t now_ms,
                  OwlGimbalSettled *out_settled)
{
    if (!ctrl || ctrl->mode == OWL_GIMBAL_MODE_UNCONFIGURED) return 0;

    /* Enforce watchdog timeout across ALL states where PWM output is active (including SETTLED). */
    if (ctrl->cal.watchdog_timeout_ms > 0 && ctrl->pwm_enabled) {
        if ((uint32_t)(now_ms - ctrl->last_heartbeat_ms) >= ctrl->cal.watchdog_timeout_ms) {
            if (ctrl->active_scan_id != 0) {
                RecordCancelledScan(ctrl, ctrl->active_scan_id);
            }
            ctrl->state = OWL_GIMBAL_STATE_FAULT_TIMEOUT;
            ctrl->pwm_enabled = 0;
            ctrl->armed = 0;
            ctrl->position_known = 0;
            ctrl->active_scan_id = 0;
            ctrl->active_point_id = 0;
            ctrl->active_seq = 0;
            ctrl->last_tick_ms = now_ms;
            return 0;
        }
    }

    if (ctrl->state == OWL_GIMBAL_STATE_MOVING) {
        uint32_t dt = (uint32_t)(now_ms - ctrl->last_tick_ms);
        if (dt > 3u * ctrl->cal.update_period_ms) {
            /* Replan from last commanded position after a long stall. */
            ctrl->start_pan_cdeg = ctrl->current_pan_cdeg;
            ctrl->start_tilt_cdeg = ctrl->current_tilt_cdeg;
            ctrl->move_start_ms = now_ms;
            ctrl->move_duration_ms = PlanDurationMs(
                &ctrl->cal,
                ctrl->target_pan_cdeg - ctrl->start_pan_cdeg,
                ctrl->target_tilt_cdeg - ctrl->start_tilt_cdeg);
            ctrl->last_tick_ms = now_ms;
            if (ctrl->move_duration_ms == 0) {
                ctrl->settle_start_ms = now_ms;
                ctrl->state = OWL_GIMBAL_STATE_SETTLING;
            }
            UpdateOutputs(ctrl);
            return 0;
        }

        uint32_t elapsed = (uint32_t)(now_ms - ctrl->move_start_ms);
        if (elapsed >= ctrl->move_duration_ms) {
            ctrl->current_pan_cdeg = ctrl->target_pan_cdeg;
            ctrl->current_tilt_cdeg = ctrl->target_tilt_cdeg;
            ctrl->settle_start_ms = now_ms;
            ctrl->state = OWL_GIMBAL_STATE_SETTLING;
        } else {
            double s = (double)elapsed / (double)ctrl->move_duration_ms;
            double f = s * s * (3.0 - 2.0 * s);
            ctrl->current_pan_cdeg = ctrl->start_pan_cdeg +
                (int32_t)llround((double)(ctrl->target_pan_cdeg - ctrl->start_pan_cdeg) * f);
            ctrl->current_tilt_cdeg = ctrl->start_tilt_cdeg +
                (int32_t)llround((double)(ctrl->target_tilt_cdeg - ctrl->start_tilt_cdeg) * f);
        }
        UpdateOutputs(ctrl);
    } else if (ctrl->state == OWL_GIMBAL_STATE_SETTLING) {
        if ((uint32_t)(now_ms - ctrl->settle_start_ms) >= ctrl->settle_duration_ms) {
            ctrl->state = OWL_GIMBAL_STATE_SETTLED;
            ctrl->position_known = 1;
            if (out_settled) {
                out_settled->scan_id = ctrl->active_scan_id;
                out_settled->point_id = ctrl->active_point_id;
                out_settled->seq = ctrl->active_seq;
                out_settled->pan_cdeg = ctrl->current_pan_cdeg;
                out_settled->tilt_cdeg = ctrl->current_tilt_cdeg;
                out_settled->estimated_settled = 1;
            }
            ctrl->last_tick_ms = now_ms;
            return 1;
        }
    }

    ctrl->last_tick_ms = now_ms;
    return 0;
}

void OwlGimbalStop(OwlGimbalController *ctrl, uint32_t scan_id, uint32_t now_ms)
{
    if (!ctrl) return;
    if (scan_id != 0) RecordCancelledScan(ctrl, scan_id);
    if (ctrl->active_scan_id != 0) RecordCancelledScan(ctrl, ctrl->active_scan_id);

    ctrl->state = OWL_GIMBAL_STATE_STOPPED;
    ctrl->pwm_enabled = 0;
    ctrl->armed = 0;
    ctrl->position_known = 0;
    ctrl->active_scan_id = 0;
    ctrl->active_point_id = 0;
    ctrl->active_seq = 0;
    ctrl->move_duration_ms = 0;
    ctrl->last_tick_ms = now_ms;
}

void OwlGimbalHeartbeat(OwlGimbalController *ctrl, uint32_t now_ms)
{
    if (!ctrl) return;
    /* Never auto-arm or auto-resume after STOP or watchdog fault. */
    ctrl->last_heartbeat_ms = now_ms;
}

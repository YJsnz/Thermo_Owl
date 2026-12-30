#include "scan_state_machine.h"
#include <string.h>

#define OWL_SCAN_DEFAULT_STOP_TIMEOUT_MS 1000u
#define OWL_SCAN_DEFAULT_MIN_TEMP_CENTI  (-5000)
#define OWL_SCAN_DEFAULT_MAX_TEMP_CENTI  15000

static void clear_action(OwlScanAction *action)
{
    if (action) {
        memset(action, 0, sizeof(*action));
    }
}

static int is_scan_in_flight(const OwlScanStateMachine *sm)
{
    return sm->state == OWL_SCAN_STATE_MOVING ||
           sm->state == OWL_SCAN_STATE_SETTLING ||
           sm->state == OWL_SCAN_STATE_MEASURING;
}

static int is_scan_active(const OwlScanStateMachine *sm)
{
    return is_scan_in_flight(sm) || sm->state == OWL_SCAN_STATE_STOPPING;
}

static int is_scan_cancelled(const OwlScanStateMachine *sm, uint32_t scan_id)
{
    if (scan_id <= sm->cancelled_scan_floor) {
        return 1;
    }
    for (uint8_t i = 0u; i < sm->cancelled_count; ++i) {
        if (sm->cancelled_scans[i] == scan_id) {
            return 1;
        }
    }
    return 0;
}

static void record_cancelled_scan(OwlScanStateMachine *sm, uint32_t scan_id)
{
    if (scan_id == 0u || is_scan_cancelled(sm, scan_id)) {
        return;
    }
    if (sm->cancelled_count < OWL_SCAN_CANCEL_HISTORY_CAP) {
        sm->cancelled_scans[sm->cancelled_count++] = scan_id;
        return;
    }
    /* Evict oldest into monotonic floor to prevent unbounded reuse of old scan IDs. */
    uint32_t evicted = sm->cancelled_scans[0];
    if (evicted > sm->cancelled_scan_floor) {
        sm->cancelled_scan_floor = evicted;
    }
    for (uint8_t i = 1u; i < OWL_SCAN_CANCEL_HISTORY_CAP; ++i) {
        sm->cancelled_scans[i - 1u] = sm->cancelled_scans[i];
    }
    sm->cancelled_scans[OWL_SCAN_CANCEL_HISTORY_CAP - 1u] = scan_id;
}

static int stopping_timed_out(const OwlScanStateMachine *sm, uint32_t now_ms)
{
    uint32_t stop_to = (sm->cfg.stop_timeout_ms > 0u)
                           ? sm->cfg.stop_timeout_ms
                           : OWL_SCAN_DEFAULT_STOP_TIMEOUT_MS;
    return (uint32_t)(now_ms - sm->stage_start_ms) >= stop_to;
}

static void enter_stopping(OwlScanStateMachine *sm,
                           OwlScanState target_state,
                           uint32_t now_ms,
                           OwlScanAction *action)
{
    sm->req_gen++;
    sm->pending_stop_gen = sm->req_gen;
    sm->stop_target_state = target_state;
    sm->stop_ack_pending = 1u;
    sm->stage_start_ms = now_ms;
    sm->state = OWL_SCAN_STATE_STOPPING;
    if (action) {
        action->kind = OWL_SCAN_ACTION_STOP;
        action->stop_scan_id = sm->active_scan_id;
        action->stop_req_gen = sm->pending_stop_gen;
    }
}

static int advance_to_next_reachable(OwlScanStateMachine *sm,
                                     uint32_t now_ms,
                                     OwlScanAction *action)
{
    while (sm->current_index < sm->target_count) {
        const OwlScanTarget *t = &sm->targets[sm->current_index];
        if (!t->reachable) {
            sm->skipped_unreachable++;
            sm->current_index++;
            continue;
        }
        sm->req_gen++;
        sm->current_attempt = 0u;
        sm->stage_start_ms = now_ms;
        sm->state = OWL_SCAN_STATE_MOVING;

        if (action) {
            action->kind = OWL_SCAN_ACTION_MOVE;
            action->move_req.scan_id = sm->active_scan_id;
            action->move_req.point_id = t->point_id;
            action->move_req.cal_id = sm->cfg.cal_id;
            action->move_req.req_gen = sm->req_gen;
            action->move_req.pan_cdeg = t->pan_cdeg;
            action->move_req.tilt_cdeg = t->tilt_cdeg;
        }
        return 1;
    }

    sm->state = OWL_SCAN_STATE_COMPLETED;
    return 0;
}

static void start_measuring(OwlScanStateMachine *sm,
                            uint32_t now_ms,
                            uint8_t attempt,
                            OwlScanAction *action)
{
    const OwlScanTarget *t = &sm->targets[sm->current_index];
    /* Every measurement / retry request gets a unique req_gen so duplicate/late
     * responses from an earlier attempt cannot consume the new attempt's retries. */
    sm->req_gen++;
    sm->current_attempt = attempt;
    sm->stage_start_ms = now_ms;
    sm->active_min_sample_ms = now_ms;
    sm->state = OWL_SCAN_STATE_MEASURING;

    if (action) {
        action->kind = OWL_SCAN_ACTION_MEASURE;
        action->measure_req.scan_id = sm->active_scan_id;
        action->measure_req.point_id = t->point_id;
        action->measure_req.req_gen = sm->req_gen;
        action->measure_req.attempt = attempt;
        action->measure_req.min_sample_time_ms = now_ms;
    }
}

static void commit_point_and_advance(OwlScanStateMachine *sm,
                                     int valid,
                                     int32_t temp_centi_c,
                                     uint32_t sample_time_ms,
                                     uint32_t now_ms,
                                     OwlScanAction *action)
{
    const OwlScanTarget *t = &sm->targets[sm->current_index];
    if (valid) {
        sm->measured_count++;
    } else {
        sm->missed_count++;
    }
    if (action) {
        action->has_point_result = 1u;
        action->point_result.scan_id = sm->active_scan_id;
        action->point_result.point_id = t->point_id;
        action->point_result.x_mm = t->x_mm;
        action->point_result.y_mm = t->y_mm;
        action->point_result.pan_cdeg = t->pan_cdeg;
        action->point_result.tilt_cdeg = t->tilt_cdeg;
        action->point_result.temp_centi_c = valid ? temp_centi_c : 0;
        action->point_result.t_mono_ms = sample_time_ms;
        action->point_result.attempt = sm->current_attempt;
        action->point_result.valid = (uint8_t)(valid ? 1u : 0u);
    }

    sm->current_index++;
    if (sm->cfg.budget_ms > 0u &&
        (uint32_t)(now_ms - sm->scan_start_ms) >= sm->cfg.budget_ms) {
        sm->budget_expired = 1u;
        sm->state = OWL_SCAN_STATE_COMPLETED;
        return;
    }
    advance_to_next_reachable(sm, now_ms, action);
}

static int check_budget_expired(OwlScanStateMachine *sm, uint32_t now_ms, OwlScanAction *action)
{
    if (sm->cfg.budget_ms > 0u &&
        (uint32_t)(now_ms - sm->scan_start_ms) >= sm->cfg.budget_ms) {
        sm->budget_expired = 1u;
        enter_stopping(sm, OWL_SCAN_STATE_COMPLETED, now_ms, action);
        return 1;
    }
    return 0;
}

static int sample_valid_for_scan(const OwlScanStateMachine *sm,
                                 const OwlSample *sample,
                                 uint32_t now_ms)
{
    if (sample->kind != OWL_SURFACE_TEMP || sample->unit != OWL_CENTI_C) {
        return 0;
    }
    if (sm->cfg.expected_boot_id != 0u && sample->boot_id != sm->cfg.expected_boot_id) {
        return 0;
    }
    if (!OwlSampleUsable(sample)) {
        return 0;
    }
    int32_t min_t = sm->cfg.min_temp_centi_c;
    int32_t max_t = sm->cfg.max_temp_centi_c;
    if (min_t == 0 && max_t == 0) {
        min_t = OWL_SCAN_DEFAULT_MIN_TEMP_CENTI;
        max_t = OWL_SCAN_DEFAULT_MAX_TEMP_CENTI;
    }
    if (sample->value < min_t || sample->value > max_t) {
        return 0;
    }
    /* Wrap-safe: must not precede measurement request and must not be in the future. */
    if ((int32_t)(sample->t_mono_ms - sm->active_min_sample_ms) < 0 ||
        (int32_t)(now_ms - sample->t_mono_ms) < 0) {
        return 0;
    }
    return 1;
}

void OwlScanInit(OwlScanStateMachine *sm)
{
    if (!sm) {
        return;
    }
    memset(sm, 0, sizeof(*sm));
    sm->state = OWL_SCAN_STATE_IDLE;
}

OwlScanStatus OwlScanStart(OwlScanStateMachine *sm,
                           uint32_t scan_id,
                           const OwlScanConfig *cfg,
                           const OwlScanTarget *targets,
                           uint32_t target_count,
                           uint32_t now_ms,
                           OwlScanAction *out_action)
{
    clear_action(out_action);
    if (!sm || !cfg || !targets || scan_id == 0u || target_count == 0u) {
        return OWL_SCAN_ERR_INVALID_ARG;
    }
    if (target_count > OWL_SCAN_MAX_TARGETS) {
        return OWL_SCAN_ERR_TOO_MANY_TARGETS;
    }
    if (!cfg->calibrated || cfg->cal_id == 0u) {
        return OWL_SCAN_ERR_UNCALIBRATED;
    }
    if (sm->fault_locked || sm->stop_ack_pending || sm->state == OWL_SCAN_STATE_FAULT) {
        return OWL_SCAN_ERR_FAULT_LOCKED;
    }
    if (is_scan_active(sm)) {
        return OWL_SCAN_ERR_BUSY;
    }
    if (is_scan_cancelled(sm, scan_id)) {
        return OWL_SCAN_ERR_CANCELLED;
    }
    if (scan_id <= sm->max_used_scan_id) {
        return OWL_SCAN_ERR_STALE_SCAN_ID;
    }

    uint32_t reachable = 0u;
    for (uint32_t i = 0u; i < target_count; ++i) {
        if (targets[i].reachable) {
            reachable++;
        }
    }
    if (reachable == 0u) {
        return OWL_SCAN_ERR_NO_REACHABLE;
    }

    sm->cfg = *cfg;
    if (sm->cfg.max_consecutive_move_timeouts == 0u) {
        sm->cfg.max_consecutive_move_timeouts = 3u;
    }
    if (sm->cfg.stop_timeout_ms == 0u) {
        sm->cfg.stop_timeout_ms = OWL_SCAN_DEFAULT_STOP_TIMEOUT_MS;
    }
    memcpy(sm->targets, targets, (size_t)target_count * sizeof(OwlScanTarget));
    sm->target_count = target_count;
    sm->reachable_count = reachable;
    sm->current_index = 0u;
    sm->active_scan_id = scan_id;
    sm->max_used_scan_id = scan_id;
    sm->scan_start_ms = now_ms;
    sm->current_attempt = 0u;
    sm->consecutive_move_timeouts = 0u;
    sm->budget_expired = 0u;
    sm->measured_count = 0u;
    sm->missed_count = 0u;
    sm->skipped_unreachable = 0u;
    sm->stop_target_state = OWL_SCAN_STATE_IDLE;

    advance_to_next_reachable(sm, now_ms, out_action);
    return OWL_SCAN_OK;
}

OwlScanStatus OwlScanOnGimbalSettled(OwlScanStateMachine *sm,
                                     uint32_t scan_id,
                                     uint32_t point_id,
                                     uint32_t req_gen,
                                     uint32_t now_ms,
                                     OwlScanAction *out_action)
{
    clear_action(out_action);
    if (!sm) {
        return OWL_SCAN_ERR_INVALID_ARG;
    }
    if (sm->state != OWL_SCAN_STATE_MOVING ||
        scan_id != sm->active_scan_id ||
        req_gen != sm->req_gen ||
        sm->current_index >= sm->target_count ||
        point_id != sm->targets[sm->current_index].point_id) {
        sm->late_settled_dropped++;
        return OWL_SCAN_OK;
    }

    if (check_budget_expired(sm, now_ms, out_action)) {
        sm->late_settled_dropped++;
        return OWL_SCAN_OK;
    }
    if (sm->cfg.move_timeout_ms > 0u &&
        (uint32_t)(now_ms - sm->stage_start_ms) >= sm->cfg.move_timeout_ms) {
        sm->late_settled_dropped++;
        sm->consecutive_move_timeouts++;
        sm->missed_count++;
        enter_stopping(sm, OWL_SCAN_STATE_FAULT, now_ms, out_action);
        return OWL_SCAN_OK;
    }

    sm->consecutive_move_timeouts = 0u;
    if (sm->cfg.extra_settle_ms > 0u) {
        sm->stage_start_ms = now_ms;
        sm->state = OWL_SCAN_STATE_SETTLING;
        return OWL_SCAN_OK;
    }
    start_measuring(sm, now_ms, 0u, out_action);
    return OWL_SCAN_OK;
}

OwlScanStatus OwlScanOnSurfaceSample(OwlScanStateMachine *sm,
                                     uint32_t scan_id,
                                     uint32_t point_id,
                                     uint32_t req_gen,
                                     const OwlSample *sample,
                                     uint32_t now_ms,
                                     OwlScanAction *out_action)
{
    clear_action(out_action);
    if (!sm || !sample) {
        return OWL_SCAN_ERR_INVALID_ARG;
    }
    if (sm->state != OWL_SCAN_STATE_MEASURING ||
        scan_id != sm->active_scan_id ||
        req_gen != sm->req_gen ||
        sm->current_index >= sm->target_count ||
        point_id != sm->targets[sm->current_index].point_id) {
        sm->late_sample_dropped++;
        return OWL_SCAN_OK;
    }

    if (check_budget_expired(sm, now_ms, out_action)) {
        sm->late_sample_dropped++;
        return OWL_SCAN_OK;
    }
    if (sm->cfg.measure_timeout_ms > 0u &&
        (uint32_t)(now_ms - sm->stage_start_ms) >= sm->cfg.measure_timeout_ms) {
        sm->late_sample_dropped++;
        if (sm->current_attempt < sm->cfg.max_retries) {
            start_measuring(sm, now_ms, (uint8_t)(sm->current_attempt + 1u), out_action);
            return OWL_SCAN_OK;
        }
        commit_point_and_advance(sm, 0, 0, now_ms, now_ms, out_action);
        return OWL_SCAN_OK;
    }

    if (!sample_valid_for_scan(sm, sample, now_ms)) {
        sm->stale_sample_rejected++;
        if (sm->current_attempt < sm->cfg.max_retries) {
            start_measuring(sm, now_ms, (uint8_t)(sm->current_attempt + 1u), out_action);
            return OWL_SCAN_OK;
        }
        commit_point_and_advance(sm, 0, 0, sample->t_mono_ms, now_ms, out_action);
        return OWL_SCAN_OK;
    }

    commit_point_and_advance(sm, 1, sample->value, sample->t_mono_ms, now_ms, out_action);
    return OWL_SCAN_OK;
}

OwlScanStatus OwlScanTick(OwlScanStateMachine *sm,
                          uint32_t now_ms,
                          OwlScanAction *out_action)
{
    clear_action(out_action);
    if (!sm) {
        return OWL_SCAN_ERR_INVALID_ARG;
    }
    if (!is_scan_active(sm)) {
        return OWL_SCAN_OK;
    }

    uint32_t elapsed = (uint32_t)(now_ms - sm->stage_start_ms);

    if (sm->state == OWL_SCAN_STATE_STOPPING) {
        if (stopping_timed_out(sm, now_ms)) {
            sm->state = OWL_SCAN_STATE_FAULT;
            sm->fault_locked = 1u;
        }
        return OWL_SCAN_OK;
    }

    if (check_budget_expired(sm, now_ms, out_action)) {
        return OWL_SCAN_OK;
    }

    if (sm->state == OWL_SCAN_STATE_SETTLING) {
        if (elapsed >= sm->cfg.extra_settle_ms) {
            start_measuring(sm, now_ms, 0u, out_action);
        }
        return OWL_SCAN_OK;
    }

    if (sm->state == OWL_SCAN_STATE_MOVING) {
        if (sm->cfg.move_timeout_ms > 0u && elapsed >= sm->cfg.move_timeout_ms) {
            sm->consecutive_move_timeouts++;
            sm->missed_count++;
            /* Require explicit stop confirmation before any new motion or scan. */
            enter_stopping(sm, OWL_SCAN_STATE_FAULT, now_ms, out_action);
        }
        return OWL_SCAN_OK;
    }

    if (sm->state == OWL_SCAN_STATE_MEASURING) {
        if (sm->cfg.measure_timeout_ms > 0u && elapsed >= sm->cfg.measure_timeout_ms) {
            if (sm->current_attempt < sm->cfg.max_retries) {
                start_measuring(sm, now_ms, (uint8_t)(sm->current_attempt + 1u), out_action);
                return OWL_SCAN_OK;
            }
            commit_point_and_advance(sm, 0, 0, now_ms, now_ms, out_action);
        }
        return OWL_SCAN_OK;
    }

    return OWL_SCAN_OK;
}

OwlScanStatus OwlScanStop(OwlScanStateMachine *sm,
                          uint32_t now_ms,
                          OwlScanAction *out_action)
{
    clear_action(out_action);
    if (!sm) {
        return OWL_SCAN_ERR_INVALID_ARG;
    }
    uint32_t stopped_id = sm->active_scan_id;
    if (stopped_id != 0u) {
        record_cancelled_scan(sm, stopped_id);
    }
    if (sm->state == OWL_SCAN_STATE_STOPPING && stopping_timed_out(sm, now_ms)) {
        sm->state = OWL_SCAN_STATE_FAULT;
        sm->fault_locked = 1u;
    }
    if (sm->fault_locked || sm->state == OWL_SCAN_STATE_FAULT) {
        sm->state = OWL_SCAN_STATE_FAULT;
        sm->fault_locked = 1u;
        sm->req_gen++;
        if (out_action) {
            out_action->kind = OWL_SCAN_ACTION_STOP;
            out_action->stop_scan_id = stopped_id;
            out_action->stop_req_gen = sm->req_gen;
        }
        return OWL_SCAN_OK;
    }
    if (is_scan_in_flight(sm)) {
        enter_stopping(sm, OWL_SCAN_STATE_CANCELLED, now_ms, out_action);
        return OWL_SCAN_OK;
    }
    sm->req_gen++;
    if (sm->state != OWL_SCAN_STATE_STOPPING) {
        sm->state = OWL_SCAN_STATE_CANCELLED;
    } else {
        if (sm->stop_target_state != OWL_SCAN_STATE_FAULT) {
            sm->stop_target_state = OWL_SCAN_STATE_CANCELLED;
        }
        sm->pending_stop_gen = sm->req_gen;
    }
    if (out_action) {
        out_action->kind = OWL_SCAN_ACTION_STOP;
        out_action->stop_scan_id = stopped_id;
        out_action->stop_req_gen = sm->req_gen;
    }
    return OWL_SCAN_OK;
}

OwlScanStatus OwlScanOnStopAck(OwlScanStateMachine *sm,
                               uint32_t scan_id,
                               uint32_t stop_req_gen,
                               uint32_t now_ms,
                               OwlScanAction *out_action)
{
    clear_action(out_action);
    if (!sm) {
        return OWL_SCAN_ERR_INVALID_ARG;
    }
    if (sm->state == OWL_SCAN_STATE_STOPPING && stopping_timed_out(sm, now_ms)) {
        sm->state = OWL_SCAN_STATE_FAULT;
        sm->fault_locked = 1u;
        sm->late_stop_ack_dropped++;
        return OWL_SCAN_OK;
    }
    if (sm->state != OWL_SCAN_STATE_STOPPING ||
        scan_id != sm->active_scan_id ||
        stop_req_gen == 0u ||
        stop_req_gen != sm->pending_stop_gen) {
        sm->late_stop_ack_dropped++;
        return OWL_SCAN_OK;
    }
    sm->stop_ack_pending = 0u;
    sm->pending_stop_gen = 0u;
    sm->state = sm->stop_target_state;
    if (sm->stop_target_state == OWL_SCAN_STATE_FAULT) {
        sm->fault_locked = 1u;
    }
    return OWL_SCAN_OK;
}

OwlScanStatus OwlScanClearFault(OwlScanStateMachine *sm,
                                uint32_t verified_cal_id,
                                uint8_t stop_confirmed_externally)
{
    if (!sm || verified_cal_id == 0u || !stop_confirmed_externally) {
        return OWL_SCAN_ERR_INVALID_ARG;
    }
    if (is_scan_active(sm)) {
        return OWL_SCAN_ERR_BUSY;
    }
    if (sm->state != OWL_SCAN_STATE_FAULT || !sm->fault_locked) {
        return OWL_SCAN_ERR_INVALID_ARG;
    }
    sm->cfg.cal_id = verified_cal_id;
    sm->fault_locked = 0u;
    sm->stop_ack_pending = 0u;
    sm->pending_stop_gen = 0u;
    sm->req_gen++;
    sm->state = OWL_SCAN_STATE_IDLE;
    return OWL_SCAN_OK;
}

double OwlScanCoverageRatio(const OwlScanStateMachine *sm)
{
    if (!sm || sm->reachable_count == 0u) {
        return 0.0;
    }
    return (double)sm->measured_count / (double)sm->reachable_count;
}

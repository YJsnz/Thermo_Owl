#include <assert.h>
#include <math.h>
#include <stdio.h>
#include "scan_state_machine.h"

static OwlScanConfig default_cfg(void)
{
    OwlScanConfig cfg = { 0 };
    cfg.cal_id = 1u;
    cfg.calibrated = 1u;
    cfg.move_timeout_ms = 2000u;
    cfg.extra_settle_ms = 100u;
    cfg.measure_timeout_ms = 500u;
    cfg.stop_timeout_ms = 1000u;
    cfg.budget_ms = 0u;
    cfg.expected_boot_id = 1u;
    cfg.max_retries = OWL_SCAN_DEFAULT_MAX_RETRIES;
    cfg.max_consecutive_move_timeouts = 2u;
    return cfg;
}

static OwlSample make_surface_sample(uint32_t t_ms, int32_t centi_c, uint32_t flags)
{
    OwlSample s = { 1u, 1u, t_ms, OWL_SURFACE_TEMP, centi_c, OWL_CENTI_C, flags };
    return s;
}

static void test_guards_and_full_scan(void)
{
    OwlScanStateMachine sm;
    OwlScanAction act;
    OwlScanInit(&sm);

    OwlScanTarget targets[3] = {
        { 1u, 0.0, 400.0, 150.0, 0, 3000, 1u },
        { 2u, 900.0, 400.0, 150.0, 6000, 3000, 0u }, /* unreachable */
        { 3u, 100.0, 600.0, 150.0, 500, 2500, 1u },
    };

    OwlScanConfig bad_cfg = default_cfg();
    bad_cfg.calibrated = 0u;
    assert(OwlScanStart(&sm, 10u, &bad_cfg, targets, 3u, 0u, &act) ==
           OWL_SCAN_ERR_UNCALIBRATED);

    OwlScanConfig cfg = default_cfg();
    assert(OwlScanStart(&sm, 10u, &cfg, targets, 3u, 0u, &act) == OWL_SCAN_OK);
    assert(act.kind == OWL_SCAN_ACTION_MOVE && act.move_req.point_id == 1u);
    uint32_t move_gen1 = act.move_req.req_gen;

    assert(OwlScanOnGimbalSettled(&sm, 10u, 1u, move_gen1, 500u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_SETTLING);
    assert(OwlScanTick(&sm, 600u, &act) == OWL_SCAN_OK);
    assert(act.kind == OWL_SCAN_ACTION_MEASURE && act.measure_req.min_sample_time_ms == 600u);
    uint32_t meas_gen_a = act.measure_req.req_gen;
    assert(meas_gen_a != move_gen1);

    /* Stale pre-settle sample rejected and triggers retry with a new unique req_gen. */
    OwlSample stale = make_surface_sample(599u, 2500, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 10u, 1u, meas_gen_a, &stale, 620u, &act) == OWL_SCAN_OK);
    assert(sm.stale_sample_rejected == 1u);
    assert(act.kind == OWL_SCAN_ACTION_MEASURE && act.measure_req.attempt == 1u);
    uint32_t meas_gen_b = act.measure_req.req_gen;
    assert(meas_gen_b != meas_gen_a);

    /* Duplicate/late response from attempt A must be dropped without consuming attempt B. */
    assert(OwlScanOnSurfaceSample(&sm, 10u, 1u, meas_gen_a, &stale, 625u, &act) == OWL_SCAN_OK);
    assert(sm.late_sample_dropped == 1u);
    assert(sm.current_attempt == 1u);

    /* Valid 0.00 C on attempt B commits point 1 and skips unreachable point 2. */
    OwlSample zero = make_surface_sample(625u, 0, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 10u, 1u, meas_gen_b, &zero, 630u, &act) == OWL_SCAN_OK);
    assert(act.has_point_result == 1u && act.point_result.valid == 1u);
    assert(act.point_result.temp_centi_c == 0);
    assert(sm.skipped_unreachable == 1u);
    assert(act.kind == OWL_SCAN_ACTION_MOVE && act.move_req.point_id == 3u);

    uint32_t move_gen2 = act.move_req.req_gen;
    assert(OwlScanOnGimbalSettled(&sm, 10u, 3u, move_gen2, 1000u, &act) == OWL_SCAN_OK);
    assert(OwlScanTick(&sm, 1100u, &act) == OWL_SCAN_OK);
    uint32_t meas_gen2 = act.measure_req.req_gen;
    OwlSample neg = make_surface_sample(1110u, -520, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 10u, 3u, meas_gen2, &neg, 1120u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_COMPLETED);
    assert(fabs(OwlScanCoverageRatio(&sm) - 1.0) < 1e-9);
}

static void test_stop_budget_and_timeout_ack(void)
{
    OwlScanStateMachine sm;
    OwlScanAction act;
    OwlScanInit(&sm);

    OwlScanTarget t[1] = { { 1u, 0.0, 500.0, 150.0, 0, 3000, 1u } };
    OwlScanConfig cfg = default_cfg();
    assert(OwlScanStart(&sm, 20u, &cfg, t, 1u, 0u, &act) == OWL_SCAN_OK);
    uint32_t gen = act.move_req.req_gen;

    /* STOP mid-move enters STOPPING; restart rejected until matching STOP ACK arrives. */
    assert(OwlScanStop(&sm, 100u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_STOPPING);
    uint32_t stop_gen20 = act.stop_req_gen;
    assert(act.kind == OWL_SCAN_ACTION_STOP && act.stop_scan_id == 20u && stop_gen20 != 0u);
    assert(OwlScanStart(&sm, 21u, &cfg, t, 1u, 150u, &act) == OWL_SCAN_ERR_FAULT_LOCKED);

    /* Mismatched stop_req_gen must be dropped and keep STOPPING. */
    assert(OwlScanOnStopAck(&sm, 20u, stop_gen20 + 99u, 155u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_STOPPING && sm.late_stop_ack_dropped == 1u);

    assert(OwlScanOnStopAck(&sm, 20u, stop_gen20, 160u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_CANCELLED);

    /* Late settled and sample dropped without changing state. */
    assert(OwlScanOnGimbalSettled(&sm, 20u, 1u, gen, 200u, &act) == OWL_SCAN_OK);
    assert(sm.late_settled_dropped == 1u);
    OwlSample late = make_surface_sample(250u, 3000, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 20u, 1u, gen, &late, 260u, &act) == OWL_SCAN_OK);
    assert(sm.late_sample_dropped == 1u);
    assert(sm.measured_count == 0u);
    assert(OwlScanStart(&sm, 20u, &cfg, t, 1u, 300u, &act) == OWL_SCAN_ERR_CANCELLED);

    /* Budget expiry during MOVING must emit STOP and wait for matching ACK before COMPLETED. */
    cfg.budget_ms = 500u;
    assert(OwlScanStart(&sm, 22u, &cfg, t, 1u, 1000u, &act) == OWL_SCAN_OK);
    assert(OwlScanTick(&sm, 1500u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_STOPPING);
    uint32_t stop_gen22 = act.stop_req_gen;
    assert(act.kind == OWL_SCAN_ACTION_STOP && act.stop_scan_id == 22u);
    assert(OwlScanStart(&sm, 23u, &cfg, t, 1u, 1550u, &act) == OWL_SCAN_ERR_FAULT_LOCKED);
    assert(OwlScanOnStopAck(&sm, 22u, stop_gen22, 1600u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_COMPLETED);

    /* Completed scan_id cannot be reused; ClearFault rejected outside FAULT lockout. */
    assert(OwlScanStart(&sm, 22u, &cfg, t, 1u, 1610u, &act) == OWL_SCAN_ERR_STALE_SCAN_ID);
    assert(OwlScanClearFault(&sm, 1u, 1u) == OWL_SCAN_ERR_INVALID_ARG);

    /* Unacknowledged STOP timeout enters FAULT lock; late ACK cannot unlock;
     * explicit OwlScanClearFault with stop confirmation is required. */
    cfg.budget_ms = 100u;
    cfg.stop_timeout_ms = 1000u;
    assert(OwlScanStart(&sm, 25u, &cfg, t, 1u, 1700u, &act) == OWL_SCAN_OK);
    assert(OwlScanTick(&sm, 1800u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_STOPPING);
    uint32_t stop_gen25 = act.stop_req_gen;
    assert(OwlScanTick(&sm, 2800u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_FAULT && sm.fault_locked == 1u);
    assert(OwlScanStart(&sm, 26u, &cfg, t, 1u, 2801u, &act) == OWL_SCAN_ERR_FAULT_LOCKED);
    assert(OwlScanOnStopAck(&sm, 25u, stop_gen25, 2900u, &act) == OWL_SCAN_OK);
    assert(sm.fault_locked == 1u);
    /* Repeated OwlScanStop during FAULT lockout must preserve FAULT so ClearFault stays usable. */
    assert(OwlScanStop(&sm, 2950u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_FAULT && sm.fault_locked == 1u);
    assert(OwlScanStart(&sm, 26u, &cfg, t, 1u, 2960u, &act) == OWL_SCAN_ERR_FAULT_LOCKED);
    assert(OwlScanClearFault(&sm, 1u, 0u) == OWL_SCAN_ERR_INVALID_ARG);
    assert(OwlScanClearFault(&sm, 1u, 1u) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_IDLE && sm.fault_locked == 0u);

    /* Matching STOP ACK arriving at/after deadline before Tick must still transition to FAULT. */
    cfg.budget_ms = 500u;
    cfg.stop_timeout_ms = 1000u;
    assert(OwlScanStart(&sm, 27u, &cfg, t, 1u, 0u, &act) == OWL_SCAN_OK);
    assert(OwlScanTick(&sm, 500u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_STOPPING);
    uint32_t stop_gen27 = act.stop_req_gen;
    uint32_t dropped_before = sm.late_stop_ack_dropped;
    assert(OwlScanOnStopAck(&sm, 27u, stop_gen27, 1501u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_FAULT && sm.fault_locked == 1u);
    assert(sm.late_stop_ack_dropped == dropped_before + 1u);
    assert(OwlScanClearFault(&sm, 1u, 1u) == OWL_SCAN_OK);

    /* Late OnGimbalSettled arriving after move_timeout_ms (before Tick) triggers STOPPING. */
    cfg.budget_ms = 0u;
    cfg.move_timeout_ms = 400u;
    assert(OwlScanStart(&sm, 28u, &cfg, t, 1u, 3000u, &act) == OWL_SCAN_OK);
    uint32_t gen28 = act.move_req.req_gen;
    assert(OwlScanOnGimbalSettled(&sm, 28u, 1u, gen28, 3450u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_STOPPING);
    assert(act.kind == OWL_SCAN_ACTION_STOP && act.stop_scan_id == 28u);
}

static void test_measure_timeout_before_tick(void)
{
    OwlScanStateMachine sm;
    OwlScanAction act;
    OwlScanInit(&sm);

    OwlScanTarget t[1] = { { 1u, 0.0, 500.0, 150.0, 0, 3000, 1u } };
    OwlScanConfig cfg = default_cfg();
    cfg.extra_settle_ms = 0u;
    cfg.measure_timeout_ms = 100u;
    assert(OwlScanStart(&sm, 40u, &cfg, t, 1u, 0u, &act) == OWL_SCAN_OK);
    uint32_t mgen0 = act.move_req.req_gen;
    assert(OwlScanOnGimbalSettled(&sm, 40u, 1u, mgen0, 20u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_MEASURING);
    uint32_t g0 = act.measure_req.req_gen;

    /* Sample taken at 21ms arrives at 500ms (after 100ms measure timeout, before Tick). */
    OwlSample late = make_surface_sample(21u, 2500, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 40u, 1u, g0, &late, 500u, &act) == OWL_SCAN_OK);
    assert(sm.late_sample_dropped == 1u);
    assert(sm.measured_count == 0u);
    assert(act.kind == OWL_SCAN_ACTION_MEASURE && act.measure_req.attempt == 1u);
    uint32_t g1 = act.measure_req.req_gen;
    assert(g1 != g0);

    /* Fresh sample on retry attempt succeeds. */
    OwlSample fresh = make_surface_sample(520u, 2600, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 40u, 1u, g1, &fresh, 525u, &act) == OWL_SCAN_OK);
    assert(act.has_point_result == 1u && act.point_result.valid == 1u);
    assert(act.point_result.temp_centi_c == 2600);
    assert(sm.state == OWL_SCAN_STATE_COMPLETED);
}

static void test_sample_validation_and_wraparound_retries(void)
{
    OwlScanStateMachine sm;
    OwlScanAction act;
    OwlScanInit(&sm);

    OwlScanTarget t[1] = { { 7u, 0.0, 500.0, 150.0, 0, 3000, 1u } };
    OwlScanConfig cfg = default_cfg();
    uint32_t start = 0xFFFFFF80u;
    assert(OwlScanStart(&sm, 30u, &cfg, t, 1u, start, &act) == OWL_SCAN_OK);
    uint32_t move_gen = act.move_req.req_gen;

    /* Settle across uint32 wraparound. */
    assert(OwlScanOnGimbalSettled(&sm, 30u, 7u, move_gen, 0xFFFFFFC0u, &act) == OWL_SCAN_OK);
    assert(OwlScanTick(&sm, 0x00000030u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_MEASURING);
    uint32_t g0 = act.measure_req.req_gen;

    /* Wrong unit (OWL_LUX) and future timestamp rejected. */
    OwlSample wrong_unit = { 1u, 1u, 0x00000035u, OWL_SURFACE_TEMP, 3000, OWL_LUX, 0u };
    assert(OwlScanOnSurfaceSample(&sm, 30u, 7u, g0, &wrong_unit, 0x00000040u, &act) == OWL_SCAN_OK);
    assert(sm.stale_sample_rejected == 1u);
    uint32_t g1 = act.measure_req.req_gen;
    assert(g1 != g0);

    OwlSample future = make_surface_sample(0x00001000u, 3000, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 30u, 7u, g1, &future, 0x00000050u, &act) == OWL_SCAN_OK);
    assert(sm.stale_sample_rejected == 2u);
    uint32_t g2 = act.measure_req.req_gen;
    assert(g2 != g1);

    /* Third invalid sample (wrong boot_id) exhausts 2 retries and commits missing point. */
    OwlSample bad_boot = { 99u, 1u, 0x00000055u, OWL_SURFACE_TEMP, 2500, OWL_CENTI_C, 0u };
    assert(OwlScanOnSurfaceSample(&sm, 30u, 7u, g2, &bad_boot, 0x00000060u, &act) == OWL_SCAN_OK);
    assert(act.has_point_result == 1u && act.point_result.valid == 0u);
    assert(sm.missed_count == 1u && sm.state == OWL_SCAN_STATE_COMPLETED);
}

int main(void)
{
    test_guards_and_full_scan();
    test_stop_budget_and_timeout_ack();
    test_measure_timeout_before_tick();
    test_sample_validation_and_wraparound_retries();
    puts("Scan state machine: OK");
    return 0;
}

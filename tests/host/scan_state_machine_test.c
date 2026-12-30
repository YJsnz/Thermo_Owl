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
    cfg.budget_ms = 0u;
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
    uint32_t gen1 = act.move_req.req_gen;

    assert(OwlScanOnGimbalSettled(&sm, 10u, 1u, gen1, 500u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_SETTLING);
    assert(OwlScanTick(&sm, 600u, &act) == OWL_SCAN_OK);
    assert(act.kind == OWL_SCAN_ACTION_MEASURE && act.measure_req.min_sample_time_ms == 600u);

    /* Stale pre-settle sample rejected and retried. */
    OwlSample stale = make_surface_sample(599u, 2500, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 10u, 1u, gen1, &stale, 620u, &act) == OWL_SCAN_OK);
    assert(sm.stale_sample_rejected == 1u);
    assert(act.kind == OWL_SCAN_ACTION_MEASURE && act.measure_req.attempt == 1u);

    /* Valid 0.00 C commits point 1 and skips unreachable point 2. */
    OwlSample zero = make_surface_sample(625u, 0, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 10u, 1u, gen1, &zero, 630u, &act) == OWL_SCAN_OK);
    assert(act.has_point_result == 1u && act.point_result.valid == 1u);
    assert(act.point_result.temp_centi_c == 0);
    assert(sm.skipped_unreachable == 1u);
    assert(act.kind == OWL_SCAN_ACTION_MOVE && act.move_req.point_id == 3u);

    uint32_t gen2 = act.move_req.req_gen;
    assert(OwlScanOnGimbalSettled(&sm, 10u, 3u, gen2, 1000u, &act) == OWL_SCAN_OK);
    assert(OwlScanTick(&sm, 1100u, &act) == OWL_SCAN_OK);
    OwlSample neg = make_surface_sample(1110u, -520, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 10u, 3u, gen2, &neg, 1120u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_COMPLETED);
    assert(fabs(OwlScanCoverageRatio(&sm) - 1.0) < 1e-9);
}

static void test_stop_revokes_and_drops_late(void)
{
    OwlScanStateMachine sm;
    OwlScanAction act;
    OwlScanInit(&sm);

    OwlScanTarget t[1] = { { 1u, 0.0, 500.0, 150.0, 0, 3000, 1u } };
    OwlScanConfig cfg = default_cfg();
    assert(OwlScanStart(&sm, 20u, &cfg, t, 1u, 0u, &act) == OWL_SCAN_OK);
    uint32_t gen = act.move_req.req_gen;

    assert(OwlScanStop(&sm, 100u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_CANCELLED);
    assert(act.kind == OWL_SCAN_ACTION_STOP && act.stop_scan_id == 20u);

    /* Late settled and sample dropped without changing state. */
    assert(OwlScanOnGimbalSettled(&sm, 20u, 1u, gen, 200u, &act) == OWL_SCAN_OK);
    assert(sm.late_settled_dropped == 1u);
    OwlSample late = make_surface_sample(250u, 3000, 0u);
    assert(OwlScanOnSurfaceSample(&sm, 20u, 1u, gen, &late, 260u, &act) == OWL_SCAN_OK);
    assert(sm.late_sample_dropped == 1u);
    assert(sm.measured_count == 0u);

    /* Re-starting the cancelled scan_id is rejected. */
    assert(OwlScanStart(&sm, 20u, &cfg, t, 1u, 300u, &act) == OWL_SCAN_ERR_CANCELLED);
}

static void test_wraparound_and_retries(void)
{
    OwlScanStateMachine sm;
    OwlScanAction act;
    OwlScanInit(&sm);

    OwlScanTarget t[1] = { { 7u, 0.0, 500.0, 150.0, 0, 3000, 1u } };
    OwlScanConfig cfg = default_cfg();
    uint32_t start = 0xFFFFFF80u;
    assert(OwlScanStart(&sm, 30u, &cfg, t, 1u, start, &act) == OWL_SCAN_OK);
    uint32_t gen = act.move_req.req_gen;

    /* Settle across uint32 wraparound. */
    assert(OwlScanOnGimbalSettled(&sm, 30u, 7u, gen, 0xFFFFFFC0u, &act) == OWL_SCAN_OK);
    assert(OwlScanTick(&sm, 0x00000030u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_MEASURING);

    /* 3 invalid samples exhaust 2 retries and commit missing point. */
    OwlSample bad = make_surface_sample(0x00000035u, 0, OWL_INVALID);
    assert(OwlScanOnSurfaceSample(&sm, 30u, 7u, gen, &bad, 0x00000040u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_MEASURING && act.measure_req.attempt == 1u);
    assert(OwlScanOnSurfaceSample(&sm, 30u, 7u, gen, &bad, 0x00000050u, &act) == OWL_SCAN_OK);
    assert(sm.state == OWL_SCAN_STATE_MEASURING && act.measure_req.attempt == 2u);
    assert(OwlScanOnSurfaceSample(&sm, 30u, 7u, gen, &bad, 0x00000060u, &act) == OWL_SCAN_OK);
    assert(act.has_point_result == 1u && act.point_result.valid == 0u);
    assert(sm.missed_count == 1u && sm.state == OWL_SCAN_STATE_COMPLETED);
}

int main(void)
{
    test_guards_and_full_scan();
    test_stop_revokes_and_drops_late();
    test_wraparound_and_retries();
    puts("Scan state machine: OK");
    return 0;
}

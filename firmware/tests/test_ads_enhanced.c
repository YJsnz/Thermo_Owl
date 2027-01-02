#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "scheduler.h"
#include "sched_internal.h"
#include "sim_core.h"

static unsigned g_checks = 0u;
static unsigned g_fails = 0u;

#define CHECK(cond, msg) do { \
    g_checks++; \
    if (!(cond)) { \
        printf("  [FAIL] %s (line %d)\n", (msg), __LINE__); \
        g_fails++; \
    } else { \
        printf("  [PASS] %s\n", (msg)); \
    } \
} while (0)

static void test_e01_v2_config_validation(void)
{
    static const ads_task_param_t tasks[2] = {
        { TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH },
        { TASK_ID_MONITOR, 200u, 200u, 20u, 8, CRIT_LOW }
    };
    ads_v2_config_t v2;
    scheduler_t *s = scheduler_create(SCHED_ADS);
    const scheduler_ops_t *ops = scheduler_get_ops(s);
    scheduler_t *edf = scheduler_create(SCHED_EDF);
    const scheduler_ops_t *edf_ops = scheduler_get_ops(edf);

    printf("-- E01 ads_v2_config_t validation --\n");
    ads_v2_config_init_default(&v2);
    CHECK(v2.flags == ADS_FLAG_ENHANCED_ALL, "E01 default enhanced flags set");
    CHECK(v2.ewma_alpha_pct == 25u && v2.vd_scale_pct == 75u &&
          v2.severe_miss_th_pm == 200u, "E01 default enhanced tuning values");

    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_ERR_STATE,
          "E01 set before init -> STATE");
    CHECK(ops->init(s, tasks, 2, NULL) == OWL_OK, "E01 valid init");
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_OK, "E01 valid v2 config");

    v2.flags = 0x80u;
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_ERR_PARAM, "E01 invalid flag bit rejected");
    ads_v2_config_init_default(&v2);
    v2.ewma_alpha_pct = 101u;
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_ERR_PARAM, "E01 ewma_alpha > 100 rejected");
    ads_v2_config_init_default(&v2);
    v2.vd_scale_pct = 49u;
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_ERR_PARAM, "E01 vd_scale < 50 rejected");
    ads_v2_config_init_default(&v2);
    v2.vd_scale_pct = 100u;
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_ERR_PARAM, "E01 vd_scale > 99 rejected");
    ads_v2_config_init_default(&v2);
    v2.severe_miss_th_pm = 1001u;
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_ERR_PARAM, "E01 severe_miss_th > 1000 rejected");

    CHECK(edf_ops->init(edf, tasks, 2, NULL) == OWL_OK, "E01 EDF init");
    ads_v2_config_init_default(&v2);
    CHECK(scheduler_set_ads_v2_config(edf, &v2) == OWL_ERR_PARAM,
          "E01 set v2 config on non-ADS policy -> PARAM");

    CHECK(scheduler_set_ads_v2_config(s, NULL) == OWL_OK, "E01 NULL resets to legacy");
    ads_v2_config_init_default(&v2);
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_OK, "E01 re-enable v2 before release");
    ops->on_release(s, TASK_ID_SENSOR, 0u);
    CHECK(scheduler_set_ads_v2_config(s, NULL) == OWL_ERR_STATE,
          "E01 late reset after release -> STATE");
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_ERR_STATE,
          "E01 late reconfigure after release -> STATE");
    {
        sched_impl_t *impl = sched_impl_from_public(s);
        CHECK(impl->v2_cfg.flags == ADS_FLAG_ENHANCED_ALL &&
              impl->jobs[0].vdeadline_ms == 75u,
              "E01 live v2 flags and virtual deadline untouched by rejected call");
    }
    scheduler_destroy(edf);
    scheduler_destroy(s);
}

static void test_e02_measured_util_and_abort(void)
{
    static const ads_task_param_t tasks[2] = {
        { TASK_ID_SENSOR,  100u, 100u, 50u, 24, CRIT_HIGH },
        { TASK_ID_MONITOR, 200u, 200u, 70u,  8, CRIT_LOW }
    };
    ads_params_t base = { 1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 2u, 110u, 0u, 0u };
    ads_v2_config_t v2;
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    printf("-- E02 measured utilization EWMA & abort accounting --\n");
    ads_v2_config_init_default(&v2);
    v2.flags = ADS_FLAG_MEASURED_UTIL;

    s = scheduler_create(SCHED_ADS);
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops->init(s, tasks, 2, &base) == OWL_OK, "E02 init");
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_OK, "E02 set v2");

    /* Simulate overload suppression in window 1 */
    memset(&st, 0, sizeof(st));
    st.now_ms = 200u; st.window_ms = 200u; st.utilization_pm = 850u;
    st.total_jobs = 10u; st.miss_jobs = 2u; st.miss_rate_pm = 200u;
    st.measured_util_pm = 900u;
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[1] == 1u, "E02 suppressed after overload");

    /* Abort a job must NOT pollute measured_util_pm with UINT32_MAX */
    ops->on_release(s, TASK_ID_SENSOR, 200u);
    (void)ops->pick_next(s, 200u);
    CHECK(scheduler_abort_job(s, TASK_ID_SENSOR, 205u) == OWL_OK, "E02 abort_job ok");
    CHECK(scheduler_collect_stats(s, 400u, &st) == OWL_OK, "E02 collect after abort");
    CHECK(st.measured_util_pm == 0u && st.miss_jobs == 1u && st.high_miss_jobs == 1u,
          "E02 abort leaves measured_util_pm=0 and counts high miss");
    ops->on_feedback(s, &st); /* advance window_start_ms to 400u */

    /* Real 20 ms execution in 200 ms window -> measured_util_pm = 100 */
    ops->on_release(s, TASK_ID_SENSOR, 400u);
    (void)ops->pick_next(s, 400u);
    ops->on_slice_end(s, TASK_ID_SENSOR, 20u, 420u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 420u);
    CHECK(scheduler_collect_stats(s, 600u, &st) == OWL_OK, "E02 collect stats");
    CHECK(st.utilization_pm == 850u && st.measured_util_pm == 100u,
          "E02 stats expose both static 850 and measured 100");
    ops->on_feedback(s, &st);
    /* EWMA: 900 -> 0 (@25%) = 675 -> 100 (@25%) = 531 */
    CHECK(impl->ewma_util_pm == 531u, "E02 EWMA smoothed 900->0->100 @25% = 531");

    /* Second low-load window completes hysteresis and unsuppresses CRIT_LOW */
    CHECK(scheduler_collect_stats(s, 800u, &st) == OWL_OK, "E02 collect window 2");
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[1] == 0u && impl->ads_in_recovery == 1u,
          "E02 recovers despite static U=850 > recover_th=800");
    scheduler_destroy(s);
}

static void test_e03_elastic_graded_and_desc_recovery(void)
{
    static const ads_task_param_t tasks[3] = {
        { TASK_ID_SENSOR,  100u, 100u, 40u, 24, CRIT_HIGH },
        { TASK_ID_OLED,    100u, 100u, 30u, 12, CRIT_LOW },
        { TASK_ID_MONITOR, 100u, 100u, 30u,  5, CRIT_LOW }
    };
    ads_params_t base = { 1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 1u, 110u, 0u, 0u };
    ads_v2_config_t v2;
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    printf("-- E03 elastic graded degradation & priority-desc recovery --\n");
    ads_v2_config_init_default(&v2);
    v2.flags = ADS_FLAG_ELASTIC_GRADED;

    s = scheduler_create(SCHED_ADS);
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops->init(s, tasks, 3, &base) == OWL_OK, "E03 init");
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_OK, "E03 set v2");

    memset(&st, 0, sizeof(st));
    st.now_ms = 200u; st.window_ms = 200u; st.utilization_pm = 1000u;
    st.total_jobs = 10u; st.miss_jobs = 1u; st.miss_rate_pm = 100u;
    ops->on_feedback(s, &st);
    CHECK(impl->effective[2].period_ms == 150u, "E03 mild overload compresses lowest-prio LOW");
    CHECK(impl->suppressed[1] == 0u && impl->suppressed[2] == 0u,
          "E03 mild overload keeps both CRIT_LOW tasks alive");

    st.now_ms = 400u; st.miss_jobs = 3u; st.miss_rate_pm = 250u;
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1u && impl->suppressed[1] == 0u,
          "E03 severe overload suppresses lowest-prio LOW first");

    st.now_ms = 600u;
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1u && impl->suppressed[1] == 1u,
          "E03 continued severe overload suppresses next LOW");

    memset(&st, 0, sizeof(st));
    st.now_ms = 800u; st.window_ms = 200u; st.utilization_pm = 600u;
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[1] == 0u && impl->suppressed[2] == 1u,
          "E03 recovery restores higher-prio LOW before lower-prio LOW");

    scheduler_destroy(s);
}

static void test_e04_hi_mode_race_and_safe_exit(void)
{
    /* Reviewer race: HIGH1(D=10), HIGH2(D=100), LOW5(D=30) all released at t=0.
       At t=10 HIGH1 misses -> enter HI mode -> LOW5 must be dropped & suppressed
       immediately so pick_next(10) returns HIGH2 (NOT LOW5).
       Clean recovery while HIGH2 is STILL active must keep HI mode until HIGH2 finishes. */
    static const ads_task_param_t tasks[3] = {
        { TASK_ID_INPUT,   100u,  10u,  5u, 30, CRIT_HIGH }, /* slot 0: HIGH1 */
        { TASK_ID_SENSOR,  200u, 100u, 20u, 24, CRIT_HIGH }, /* slot 1: HIGH2 */
        { TASK_ID_MONITOR, 200u,  30u, 10u,  5, CRIT_LOW  }  /* slot 2: LOW5  */
    };
    ads_params_t base = { 1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 1u, 110u, 0u, 0u };
    ads_v2_config_t v2;
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    printf("-- E04 EDF-VD HI-mode race protection & safe exit --\n");
    ads_v2_config_init_default(&v2);
    v2.flags = ADS_FLAG_EDF_VD;

    s = scheduler_create(SCHED_ADS);
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops->init(s, tasks, 3, &base) == OWL_OK, "E04 init");
    CHECK(scheduler_set_ads_v2_config(s, &v2) == OWL_OK, "E04 set v2");

    ops->on_release(s, TASK_ID_INPUT,   0u);
    ops->on_release(s, TASK_ID_SENSOR,  0u);
    ops->on_release(s, TASK_ID_MONITOR, 0u);
    CHECK(impl->jobs[1].vdeadline_ms == 75u && impl->jobs[1].deadline_ms == 100u,
          "E04 LC mode sets HIGH2 virtual deadline to 75 (true 100)");

    /* At t=10, HIGH1 expires -> HI mode triggered immediately */
    CHECK(ops->pick_next(s, 10u) == (int)TASK_ID_SENSOR,
          "E04 HI mode drops LOW5 and picks HIGH2 immediately");
    CHECK(impl->ads_hi_mode == 1u, "E04 ads_hi_mode == 1");
    CHECK(impl->suppressed[2] == 1u && impl->jobs[2].state == JOB_STATE_DROPPED,
          "E04 LOW5 suppressed and dropped from heap");
    CHECK(impl->jobs[1].vdeadline_ms == impl->jobs[1].deadline_ms,
          "E04 HIGH2 restored to true deadline 100 in HI mode");

    /* Clean feedback while HIGH2 is STILL active must NOT exit HI mode or unsuppress LOW5 */
    memset(&st, 0, sizeof(st));
    st.now_ms = 20u; st.window_ms = 20u; st.utilization_pm = 200u;
    ops->on_feedback(s, &st);
    CHECK(impl->ads_hi_mode == 1u && impl->suppressed[2] == 1u,
          "E04 stays in HI mode and keeps LOW5 suppressed while HIGH2 is active");
    ops->on_release(s, TASK_ID_MONITOR, 20u);
    CHECK(impl->jobs[2].state == JOB_STATE_DROPPED,
          "E04 LOW5 re-release dropped while still in HI mode");
    CHECK(ops->pick_next(s, 20u) == (int)TASK_ID_SENSOR,
          "E04 pick_next remains HIGH2 while still in HI mode");

    /* Complete HIGH2, then clean feedback exits HI mode and re-admits LOW5 */
    ops->on_job_complete(s, TASK_ID_SENSOR, 25u);
    st.now_ms = 40u; st.window_ms = 20u; st.utilization_pm = 200u;
    ops->on_feedback(s, &st);
    CHECK(impl->ads_hi_mode == 0u && impl->suppressed[2] == 0u,
          "E04 exits HI mode cleanly and unsuppresses LOW5 after HIGH2 finishes");

    /* New HIGH2 release in LC mode gets virtual deadline again (40 + 75 = 115) */
    ops->on_release(s, TASK_ID_SENSOR, 40u);
    CHECK(impl->jobs[1].vdeadline_ms == 115u && impl->jobs[1].deadline_ms == 140u,
          "E04 new HIGH release after exit uses virtual deadline 75%");
    scheduler_destroy(s);
}

static void run_bench_case(const char *label, sched_policy_t pol,
                           int use_v2, uint32_t seed, uint32_t duration_ms,
                           const ads_task_param_t *tasks, int n,
                           uint32_t *high_miss_out, uint32_t *low_comp_out)
{
    sim_config_t sc;
    sim_result_t *r = (sim_result_t *)malloc(sizeof(*r));
    uint32_t high_miss = 0u, low_comp = 0u;
    size_t i;

    memset(&sc, 0, sizeof(sc));
    sc.duration_ms = duration_ms;
    sc.quantum_ms = 1u;
    sc.feedback_window_ms = 200u;
    sc.seed = seed;
    sc.tasks = tasks;
    sc.task_count = n;
    sc.params = NULL;
    memset(r, 0, sizeof(*r));
    if (use_v2) {
        ads_v2_config_t v2;
        ads_v2_config_init_default(&v2);
        CHECK(sim_run_ads_v2(&sc, &v2, r) == OWL_OK, label);
    } else {
        CHECK(sim_run(pol, &sc, r) == OWL_OK, label);
    }
    for (i = 0u; i < r->jobs && i < SIM_MAX_EVENTS; ++i) {
        uint16_t tid = r->job_records[i].task_id;
        int k;
        criticality_t crit = CRIT_LOW;
        for (k = 0; k < n; ++k) {
            if (tasks[k].task_id == tid) { crit = tasks[k].criticality; break; }
        }
        if (crit == CRIT_HIGH &&
            (r->job_records[i].status == SIM_JOB_DROPPED ||
             r->job_records[i].status == SIM_JOB_OVERRUN)) {
            high_miss++;
        }
        if (crit == CRIT_LOW && r->job_records[i].status == SIM_JOB_COMPLETE) {
            low_comp++;
        }
    }
    printf("  [BENCH] %-10s seed=%u jobs=%4u comp=%4u miss=%3u high_miss=%2u low_comp=%3u cpu=%.3f\n",
           label, seed, r->jobs, r->completions, r->misses, high_miss, low_comp,
           (double)r->executed_ms / (double)sc.duration_ms);
    if (high_miss_out) *high_miss_out = high_miss;
    if (low_comp_out) *low_comp_out = low_comp;
    free(r);
}

static void test_e05_heavy_overload_multi_seed(void)
{
    /* Heavy overload workload (static U = 1350 pm) across 3 seeds */
    static const ads_task_param_t tasks[5] = {
        { TASK_ID_INPUT,     50u,  50u, 10u, 28, CRIT_HIGH }, /* 200 pm */
        { TASK_ID_SENSOR,    50u,  50u, 15u, 24, CRIT_HIGH }, /* 300 pm */
        { TASK_ID_ALGORITHM, 60u,  60u, 15u, 20, CRIT_MID  }, /* 250 pm */
        { TASK_ID_OLED,     100u, 100u, 30u, 12, CRIT_LOW  }, /* 300 pm */
        { TASK_ID_MONITOR,  100u, 100u, 30u,  5, CRIT_LOW  }  /* 300 pm */
    };
    static const uint32_t seeds[3] = { 2026u, 2027u, 2028u };
    int i;

    printf("-- E05 multi-seed heavy-overload sim benchmark (U=1350 pm) --\n");
    for (i = 0; i < 3; ++i) {
        uint32_t leg_hm = 0u, leg_lc = 0u, v2_hm = 0u, v2_lc = 0u;
        run_bench_case("FP",         SCHED_FIXED_PRIO, 0, seeds[i], 2000u, tasks, 5, NULL,    NULL);
        run_bench_case("EDF",        SCHED_EDF,        0, seeds[i], 2000u, tasks, 5, NULL,    NULL);
        run_bench_case("ADS_legacy", SCHED_ADS,        0, seeds[i], 2000u, tasks, 5, &leg_hm, &leg_lc);
        run_bench_case("ADS_v2",     SCHED_ADS,        1, seeds[i], 2000u, tasks, 5, &v2_hm,  &v2_lc);
        CHECK(v2_hm == 0u, "E05 ADS_v2 zero CRIT_HIGH misses");
        CHECK(v2_lc > leg_lc, "E05 ADS_v2 strictly more CRIT_LOW completions than legacy");
    }
}

int main(void)
{
    test_e01_v2_config_validation();
    test_e02_measured_util_and_abort();
    test_e03_elastic_graded_and_desc_recovery();
    test_e04_hi_mode_race_and_safe_exit();
    test_e05_heavy_overload_multi_seed();
    printf("ads_enhanced checks=%u failures=%u\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

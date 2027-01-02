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

static void test_e01_param_validation(void)
{
    static const ads_task_param_t tasks[2] = {
        { TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH },
        { TASK_ID_MONITOR, 200u, 200u, 20u, 8, CRIT_LOW }
    };
    ads_params_t cfg;
    scheduler_t *s = scheduler_create(SCHED_ADS);
    const scheduler_ops_t *ops = scheduler_get_ops(s);

    printf("-- E01 enhanced params & validation --\n");
    ads_params_init_enhanced(&cfg);
    CHECK(cfg.flags == ADS_FLAG_ENHANCED_ALL, "E01 default enhanced flags set");
    CHECK(cfg.ewma_alpha_pct == 25u && cfg.vd_scale_pct == 75u &&
          cfg.severe_miss_th_pm == 200u, "E01 default enhanced tuning values");
    CHECK(ops->init(s, tasks, 2, &cfg) == OWL_OK, "E01 valid enhanced init");
    ops->deinit(s);

    cfg.flags = 0x80u;
    CHECK(ops->init(s, tasks, 2, &cfg) == OWL_ERR_PARAM, "E01 invalid flag bit rejected");
    ads_params_init_enhanced(&cfg);
    cfg.ewma_alpha_pct = 101u;
    CHECK(ops->init(s, tasks, 2, &cfg) == OWL_ERR_PARAM, "E01 ewma_alpha > 100 rejected");
    ads_params_init_enhanced(&cfg);
    cfg.vd_scale_pct = 49u;
    CHECK(ops->init(s, tasks, 2, &cfg) == OWL_ERR_PARAM, "E01 vd_scale < 50 rejected");
    ads_params_init_enhanced(&cfg);
    cfg.vd_scale_pct = 100u;
    CHECK(ops->init(s, tasks, 2, &cfg) == OWL_ERR_PARAM, "E01 vd_scale > 99 rejected");
    ads_params_init_enhanced(&cfg);
    cfg.severe_miss_th_pm = 1001u;
    CHECK(ops->init(s, tasks, 2, &cfg) == OWL_ERR_PARAM, "E01 severe_miss_th > 1000 rejected");
    scheduler_destroy(s);
}

static void test_e02_measured_util_ewma_recovery(void)
{
    /* Static U = 500 + 350 = 850 (> recover_th_pm 800), so legacy ADS never recovers.
       With ADS_FLAG_MEASURED_UTIL, actual CPU util ~250 allows recovery. */
    static const ads_task_param_t tasks[2] = {
        { TASK_ID_SENSOR,  100u, 100u, 50u, 24, CRIT_HIGH },
        { TASK_ID_MONITOR, 200u, 200u, 70u,  8, CRIT_LOW }
    };
    ads_params_t cfg;
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    printf("-- E02 measured utilization EWMA recovery --\n");
    ads_params_init_enhanced(&cfg);
    cfg.flags = ADS_FLAG_MEASURED_UTIL;
    cfg.recover_windows = 2u;

    s = scheduler_create(SCHED_ADS);
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops->init(s, tasks, 2, &cfg) == OWL_OK, "E02 init");

    /* Simulate overload suppression via high miss rate in window 1 */
    memset(&st, 0, sizeof(st));
    st.now_ms = 200u; st.window_ms = 200u; st.utilization_pm = 850u;
    st.total_jobs = 10u; st.miss_jobs = 2u; st.miss_rate_pm = 200u;
    st.measured_util_pm = 900u;
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[1] == 1u, "E02 suppressed after overload");

    /* Now real CPU load drops to 100 pm even though static U stays 850 pm */
    ops->on_release(s, TASK_ID_SENSOR, 200u);
    (void)ops->pick_next(s, 200u);
    ops->on_slice_end(s, TASK_ID_SENSOR, 20u, 220u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 220u);
    CHECK(scheduler_collect_stats(s, 400u, &st) == OWL_OK, "E02 collect stats");
    CHECK(st.utilization_pm == 850u && st.measured_util_pm == 100u,
          "E02 stats expose both static 850 and measured 100");
    ops->on_feedback(s, &st);
    CHECK(impl->ewma_util_pm == 700u, "E02 EWMA smoothed 900->100 @25% = 700");

    /* Second low-load window completes hysteresis and unsuppresses CRIT_LOW */
    CHECK(scheduler_collect_stats(s, 600u, &st) == OWL_OK, "E02 collect window 2");
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[1] == 0u && impl->ads_in_recovery == 1u,
          "E02 recovers despite static U=850 > recover_th=800");
    scheduler_destroy(s);
}

static void test_e03_elastic_graded_and_desc_recovery(void)
{
    static const ads_task_param_t tasks[3] = {
        { TASK_ID_SENSOR,  100u, 100u, 40u, 24, CRIT_HIGH },
        { TASK_ID_OLED,    100u, 100u, 30u, 12, CRIT_LOW }, /* higher-prio LOW */
        { TASK_ID_MONITOR, 100u, 100u, 30u,  5, CRIT_LOW }  /* lower-prio LOW */
    };
    ads_params_t cfg;
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    printf("-- E03 elastic graded degradation & priority-desc recovery --\n");
    ads_params_init_enhanced(&cfg);
    cfg.flags = ADS_FLAG_ELASTIC_GRADED;
    cfg.recover_windows = 1u;

    s = scheduler_create(SCHED_ADS);
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops->init(s, tasks, 3, &cfg) == OWL_OK, "E03 init");

    /* Mild overload: miss_rate=100 (between miss_th=50 and severe_th=200), high_miss=0 */
    memset(&st, 0, sizeof(st));
    st.now_ms = 200u; st.window_ms = 200u; st.utilization_pm = 1000u;
    st.total_jobs = 10u; st.miss_jobs = 1u; st.miss_rate_pm = 100u;
    ops->on_feedback(s, &st);
    CHECK(impl->effective[2].period_ms == 150u, "E03 mild overload compresses lowest-prio LOW");
    CHECK(impl->suppressed[1] == 0u && impl->suppressed[2] == 0u,
          "E03 mild overload keeps both CRIT_LOW tasks alive");

    /* Severe overload: miss_rate=250 >= severe_th=200 -> suppress ONE lowest-prio LOW */
    st.now_ms = 400u; st.miss_jobs = 3u; st.miss_rate_pm = 250u;
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1u && impl->suppressed[1] == 0u,
          "E03 severe overload suppresses lowest-prio LOW first");

    /* Second severe overload suppresses the next LOW */
    st.now_ms = 600u;
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1u && impl->suppressed[1] == 1u,
          "E03 continued severe overload suppresses next LOW");

    /* Recovery unsuppresses highest-prio CRIT_LOW (OLED, prio=12) first */
    memset(&st, 0, sizeof(st));
    st.now_ms = 800u; st.window_ms = 200u; st.utilization_pm = 600u;
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[1] == 0u && impl->suppressed[2] == 1u,
          "E03 recovery restores higher-prio LOW before lower-prio LOW");

    scheduler_destroy(s);
}

static void test_e04_edf_vd_protection_and_mode_switch(void)
{
    static const ads_task_param_t tasks[2] = {
        { TASK_ID_SENSOR,  100u, 100u, 20u, 24, CRIT_HIGH }, /* vD = 75 */
        { TASK_ID_MONITOR, 100u,  85u, 20u,  8, CRIT_LOW }   /* D = 85 */
    };
    ads_params_t cfg;
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    printf("-- E04 EDF-VD virtual deadline & HI-mode switch --\n");
    ads_params_init_enhanced(&cfg);
    cfg.flags = ADS_FLAG_EDF_VD;
    cfg.recover_windows = 1u;

    s = scheduler_create(SCHED_ADS);
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops->init(s, tasks, 2, &cfg) == OWL_OK, "E04 init");

    /* In LC mode, CRIT_HIGH (D=100, vD=75) beats CRIT_LOW (D=85) */
    ops->on_release(s, TASK_ID_MONITOR, 0u);
    ops->on_release(s, TASK_ID_SENSOR, 0u);
    CHECK(impl->jobs[0].vdeadline_ms == 75u && impl->jobs[0].deadline_ms == 100u,
          "E04 CRIT_HIGH gets virtual deadline 75 (true 100)");
    CHECK(ops->pick_next(s, 0u) == (int)TASK_ID_SENSOR,
          "E04 EDF-VD picks CRIT_HIGH ahead of earlier-true-deadline CRIT_LOW");

    /* Trigger CRIT_HIGH overrun -> enters HI mode and restores true deadlines in heap */
    ops->on_slice_end(s, TASK_ID_SENSOR, 25u, 25u);
    CHECK(impl->ads_hi_mode == 1u, "E04 CRIT_HIGH overrun triggers HI mode");
    CHECK(impl->jobs[1].vdeadline_ms == impl->jobs[1].deadline_ms,
          "E04 live job keeps true deadline after mode switch");
    CHECK(impl->window_high_miss_jobs == 1u, "E04 high_miss_jobs incremented");

    /* Clean recovery window exits HI mode */
    memset(&st, 0, sizeof(st));
    st.now_ms = 200u; st.window_ms = 200u; st.utilization_pm = 400u;
    ops->on_feedback(s, &st);
    CHECK(impl->ads_hi_mode == 0u, "E04 clean recovery exits HI mode");
    scheduler_destroy(s);
}

static void run_sim_summary(const char *label, sched_policy_t pol,
                            const ads_params_t *params,
                            const ads_task_param_t *tasks, int n,
                            uint32_t *high_miss_out, uint32_t *low_comp_out)
{
    sim_config_t sc;
    sim_result_t *r = (sim_result_t *)malloc(sizeof(*r));
    uint32_t high_miss = 0u, low_comp = 0u;
    size_t i;

    memset(&sc, 0, sizeof(sc));
    sc.duration_ms = 1000u;
    sc.quantum_ms = 1u;
    sc.feedback_window_ms = 200u;
    sc.seed = 2026u;
    sc.tasks = tasks;
    sc.task_count = n;
    sc.params = params;
    memset(r, 0, sizeof(*r));
    CHECK(sim_run(pol, &sc, r) == OWL_OK, label);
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
    printf("  [BENCH] %-10s jobs=%3u comp=%3u miss=%3u high_miss=%2u low_comp=%3u cpu=%.3f\n",
           label, r->jobs, r->completions, r->misses, high_miss, low_comp,
           (double)r->executed_ms / (double)sc.duration_ms);
    if (high_miss_out) *high_miss_out = high_miss;
    if (low_comp_out) *low_comp_out = low_comp;
    free(r);
}

static void test_e05_sim_benchmark(void)
{
    /* Mixed-criticality mild-overload workload (static U = 1050 pm) */
    static const ads_task_param_t tasks[5] = {
        { TASK_ID_INPUT,     40u,  40u,  6u, 28, CRIT_HIGH }, /* 150 pm */
        { TASK_ID_SENSOR,    50u,  50u, 10u, 24, CRIT_HIGH }, /* 200 pm */
        { TASK_ID_ALGORITHM, 60u,  60u, 12u, 20, CRIT_MID  }, /* 200 pm */
        { TASK_ID_OLED,      80u,  80u, 20u, 12, CRIT_LOW  }, /* 250 pm */
        { TASK_ID_MONITOR,   80u,  80u, 20u,  5, CRIT_LOW  }  /* 250 pm */
    };
    ads_params_t enh;
    uint32_t leg_hm = 0u, leg_lc = 0u, v2_hm = 0u, v2_lc = 0u;

    printf("-- E05 sim_run benchmark (FP vs EDF vs ADS legacy vs ADS v2) --\n");
    ads_params_init_enhanced(&enh);
    run_sim_summary("FP",         SCHED_FIXED_PRIO, NULL, tasks, 5, NULL,    NULL);
    run_sim_summary("EDF",        SCHED_EDF,        NULL, tasks, 5, NULL,    NULL);
    run_sim_summary("ADS_legacy", SCHED_ADS,        NULL, tasks, 5, &leg_hm, &leg_lc);
    run_sim_summary("ADS_v2",     SCHED_ADS,        &enh, tasks, 5, &v2_hm,  &v2_lc);
    CHECK(v2_hm == 0u, "E05 ADS_v2 achieves zero CRIT_HIGH misses");
    CHECK(v2_lc >= leg_lc, "E05 ADS_v2 preserves >= CRIT_LOW completions vs legacy");
}

int main(void)
{
    test_e01_param_validation();
    test_e02_measured_util_ewma_recovery();
    test_e03_elastic_graded_and_desc_recovery();
    test_e04_edf_vd_protection_and_mode_switch();
    test_e05_sim_benchmark();
    printf("ads_enhanced checks=%u failures=%u\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

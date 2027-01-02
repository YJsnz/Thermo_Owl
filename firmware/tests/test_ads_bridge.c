/**
 * @file    test_ads_bridge.c
 * @brief   真 9 线程 Runtime <-> ADS 桥接层并发集成测试。
 */
#include <stdio.h>
#include <string.h>
#include "osal.h"
#include "task_manager.h"
#include "task_config.h"
#include "task_runtime.h"
#include "ads_bridge.h"
#include "owl_shared_state.h"

static unsigned g_checks = 0u;
static unsigned g_fails = 0u;
#define CHECK(cond, msg) do { \
    g_checks++; \
    if (!(cond)) { printf("  [FAIL] %s\n", (msg)); g_fails++; } \
    else { printf("  [PASS] %s\n", (msg)); } \
} while (0)

static volatile uint32_t g_sensor_seq = 0u;
static volatile uint32_t g_algo_runs = 0u;

static void sensor_entry(void *arg)
{
    owl_sensor_snapshot_t s;
    (void)arg;
    memset(&s, 0, sizeof(s));
    s.seq = ++g_sensor_seq;
    s.ts_ms = osal_time_now_ms();
    s.temp_mc = 25000 + (int32_t)(s.seq * 10u);
    s.rh_permil = 500u;
    s.lux = 300u;
    s.valid = 1u;
    (void)owl_shared_write_sensor(&s);
}

static void algo_entry(void *arg)
{
    owl_sensor_snapshot_t s;
    owl_algo_snapshot_t a;
    (void)arg;
    if (owl_shared_read_sensor(&s) == OWL_OK && s.valid) {
        memset(&a, 0, sizeof(a));
        a.seq = s.seq;
        a.ts_ms = osal_time_now_ms();
        a.filtered_temp_mc = s.temp_mc;
        a.trend_mc_per_s = 0;
        a.anomaly = 0u;
        a.valid = 1u;
        (void)owl_shared_write_algo(&a);
        g_algo_runs++;
    }
}

static void noop_entry(void *arg)
{
    (void)arg;
}

static void test_nine_threads_with_ads(void)
{
    static const ads_task_param_t s2_tasks[TASK_ID_COUNT] = {
        { TASK_ID_SENSOR,    100u,  100u,  20u, 24, CRIT_HIGH },
        { TASK_ID_ALGORITHM, 200u,  200u,  30u, 26, CRIT_HIGH },
        { TASK_ID_GIMBAL,    100u,  100u,  10u, 22, CRIT_MID  },
        { TASK_ID_OLED,      200u,  200u,  20u, 18, CRIT_MID  },
        { TASK_ID_TFT,       500u,  500u,  40u, 14, CRIT_LOW  },
        { TASK_ID_INPUT,     100u,  100u,   6u, 20, CRIT_MID  },
        { TASK_ID_NETWORK,   1000u, 1000u, 30u, 16, CRIT_MID  },
        { TASK_ID_SCHEDULER, 50u,   50u,    6u, 30, CRIT_HIGH },
        { TASK_ID_MONITOR,   1000u, 1000u, 10u,  8, CRIT_LOW  }
    };
    ads_params_t cfg = { 1u, 100u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u };
    ads_bridge_t bridge;
    task_runtime_start_result_t sres;
    task_runtime_stop_result_t eres;
    ads_bridge_diag_t diag;
    owl_algo_snapshot_t algo;
    int i;

    printf("-- B01 nine threads + ADS + shared state --\n");
    g_sensor_seq = 0u;
    g_algo_runs = 0u;
    memset(&bridge, 0, sizeof(bridge));

    CHECK(osal_init() == OWL_OK, "B01 osal_init");
    CHECK(owl_shared_state_init() == OWL_OK, "B01 shared_state_init");
    CHECK(task_manager_init() == OWL_OK, "B01 task_manager_init");
    CHECK(ads_bridge_init(&bridge, SCHED_ADS, s2_tasks, TASK_ID_COUNT, &cfg) == OWL_OK,
          "B01 ads_bridge_init");
    CHECK(task_manager_set_scheduler(ads_bridge_ops(&bridge)) == OWL_OK,
          "B01 bind ADS ops to task_manager");

    task_config_reset_entries();
    for (i = 1; i <= TASK_ID_COUNT; ++i) {
        (void)task_config_set_entry((task_id_t)i, noop_entry, NULL);
    }
    CHECK(task_config_set_entry(TASK_ID_SENSOR, sensor_entry, NULL) == OWL_OK,
          "B01 inject SensorTask entry");
    CHECK(task_config_set_entry(TASK_ID_ALGORITHM, algo_entry, NULL) == OWL_OK,
          "B01 inject AlgorithmTask entry");
    CHECK(task_config_register_all() == TASK_ID_COUNT, "B01 register 9 tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "B01 load default deps");

    CHECK(task_runtime_start_all(&sres) == OWL_OK && sres.started == TASK_ID_COUNT,
          "B01 start all 9 threads in topo order");
    osal_sleep_ms(260u);
    ads_bridge_shutdown(&bridge);
    CHECK(task_runtime_stop_all(&eres) == OWL_OK && eres.stopped == TASK_ID_COUNT,
          "B01 stop all 9 threads in reverse topo order");

    CHECK(ads_bridge_get_diag(&bridge, &diag) == OWL_OK, "B01 get bridge diag");
    CHECK(diag.admitted >= 9u && diag.callbacks_done >= 9u, "B01 all 9 threads admitted & callbacks done");
    CHECK(diag.completed <= diag.callbacks_done, "B01 core completed <= callbacks_done");
    CHECK(diag.feedback_windows >= 1u, "B01 feedback window processed");
    CHECK(g_sensor_seq >= 1u && g_algo_runs >= 1u, "B01 sensor->algo data flow active");
    CHECK(owl_shared_read_algo(&algo) == OWL_OK && algo.valid == 1u,
          "B01 algo snapshot valid");

    CHECK(task_manager_set_scheduler(NULL) == OWL_OK, "B01 unbind scheduler");
    ads_bridge_deinit(&bridge);
    (void)task_manager_deinit();
    owl_shared_state_deinit();
    task_config_reset_entries();
}

static void test_overload_suppression_and_period_sync(void)
{
    static const ads_task_param_t overload[2] = {
        { TASK_ID_SENSOR, 100u, 100u, 70u, 24, CRIT_HIGH },
        { TASK_ID_TFT,    100u, 100u, 60u, 14, CRIT_LOW  }
    };
    ads_params_t cfg = { 1u, 100u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u };
    ads_bridge_t bridge;
    const task_sched_ops_t *ops;
    uint32_t eff_period = 0u;
    ads_bridge_diag_t diag;

    printf("-- B02 overload suppression & dynamic period --\n");
    memset(&bridge, 0, sizeof(bridge));
    CHECK(ads_bridge_init(&bridge, SCHED_ADS, overload, 2, &cfg) == OWL_OK,
          "B02 init overload bridge");
    ops = ads_bridge_ops(&bridge);
    CHECK(ops != NULL && ops->get_period_ms != NULL, "B02 ops expose get_period_ms");

    /* Force a feedback window on the overloaded set (U = 1.30 > 1.0) */
    osal_sleep_ms(115u);
    CHECK(ops->on_task_ready(TASK_ID_SENSOR, ops->ctx) == OWL_OK,
          "B02 CRIT_HIGH admitted under overload");
    CHECK(ops->on_task_ready(TASK_ID_TFT, ops->ctx) == OWL_ERR_FULL,
          "B02 CRIT_LOW rejected under overload");
    CHECK(ads_bridge_get_effective_period(&bridge, TASK_ID_TFT, &eff_period) == OWL_OK,
          "B02 query effective period");
    CHECK(eff_period == 150u, "B02 CRIT_LOW effective period stretched 100->150");
    CHECK(ops->get_period_ms(TASK_ID_TFT, ops->ctx) == 150u,
          "B02 get_period_ms returns stretched period");
    CHECK(ads_bridge_get_diag(&bridge, &diag) == OWL_OK && diag.rejected == 1u,
          "B02 diag tracks rejected release");

    ads_bridge_deinit(&bridge);
}

typedef struct {
    const task_sched_ops_t *ops;
    uint16_t task_id;
    osal_mutex_t *log_lock;
    uint16_t *order;
    int *order_len;
    uint32_t exec_ms;
    int rc;
} waiter_ctx_t;

static void waiter_thread_entry(void *arg)
{
    waiter_ctx_t *w = (waiter_ctx_t *)arg;
    w->rc = w->ops->on_task_ready(w->task_id, w->ops->ctx);
    if (w->rc == OWL_OK) {
        (void)osal_mutex_lock(w->log_lock, OSAL_WAIT_FOREVER);
        w->order[(*w->order_len)++] = w->task_id;
        (void)osal_mutex_unlock(w->log_lock);
        if (w->exec_ms > 0u) osal_sleep_ms(w->exec_ms);
        w->ops->on_task_done(w->task_id, w->exec_ms, w->ops->ctx);
    }
}

static void check_policy_order(sched_policy_t pol, const char *label,
                               uint16_t exp_first, uint16_t exp_second)
{
    static const ads_task_param_t tasks[3] = {
        { TASK_ID_GIMBAL,    500u, 500u, 20u, 30, CRIT_HIGH }, /* holder */
        { TASK_ID_SENSOR,    100u, 100u, 20u, 24, CRIT_HIGH }, /* earlier deadline */
        { TASK_ID_ALGORITHM, 200u, 200u, 20u, 26, CRIT_HIGH }  /* higher priority */
    };
    ads_params_t cfg = { 1u, 10000u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u };
    ads_bridge_t bridge;
    const task_sched_ops_t *ops;
    osal_mutex_t *log_lock = osal_mutex_create();
    uint16_t order[2] = { 0u, 0u };
    int order_len = 0;
    waiter_ctx_t w1, w2;
    osal_thread_t *t1, *t2;
    char msg[96];

    memset(&bridge, 0, sizeof(bridge));
    CHECK(ads_bridge_init(&bridge, pol, tasks, 3, &cfg) == OWL_OK, label);
    ops = ads_bridge_ops(&bridge);

    /* Hold execution slot with GIMBAL while SENSOR (1) then ALGORITHM (2) wait. */
    CHECK(ops->on_task_ready(TASK_ID_GIMBAL, ops->ctx) == OWL_OK, "B04 holder acquires slot");

    memset(&w1, 0, sizeof(w1));
    w1.ops = ops; w1.task_id = TASK_ID_SENSOR; w1.log_lock = log_lock;
    w1.order = order; w1.order_len = &order_len; w1.exec_ms = 5u;

    memset(&w2, 0, sizeof(w2));
    w2.ops = ops; w2.task_id = TASK_ID_ALGORITHM; w2.log_lock = log_lock;
    w2.order = order; w2.order_len = &order_len; w2.exec_ms = 5u;

    t1 = osal_thread_create("w_s", waiter_thread_entry, &w1, 4096u, 16);
    osal_sleep_ms(30u);
    t2 = osal_thread_create("w_a", waiter_thread_entry, &w2, 4096u, 16);
    osal_sleep_ms(30u);
    (void)osal_thread_start(t1);
    osal_sleep_ms(25u);
    (void)osal_thread_start(t2);
    osal_sleep_ms(35u);

    /* Release holder: bridge must wake the policy-selected task first. */
    ops->on_task_done(TASK_ID_GIMBAL, 1u, ops->ctx);
    (void)osal_thread_join(t1, 2000u);
    (void)osal_thread_join(t2, 2000u);

    snprintf(msg, sizeof(msg), "B04 %s exec order [%u,%u] got [%u,%u]",
             label, (unsigned)exp_first, (unsigned)exp_second,
             (unsigned)order[0], (unsigned)order[1]);
    CHECK(order_len == 2 && order[0] == exp_first && order[1] == exp_second, msg);

    ads_bridge_deinit(&bridge);
    osal_mutex_destroy(log_lock);
}

static void test_four_policy_execution_order(void)
{
    printf("-- B04 four-policy real execution order --\n");
    check_policy_order(SCHED_FIFO,       "FIFO",       TASK_ID_SENSOR,    TASK_ID_ALGORITHM);
    check_policy_order(SCHED_FIXED_PRIO, "FIXED_PRIO", TASK_ID_ALGORITHM, TASK_ID_SENSOR);
    check_policy_order(SCHED_EDF,        "EDF",        TASK_ID_SENSOR,    TASK_ID_ALGORITHM);
    check_policy_order(SCHED_ADS,        "ADS",        TASK_ID_SENSOR,    TASK_ID_ALGORITHM);
}

static void test_completion_and_window_accounting(void)
{
    static const ads_task_param_t tasks[2] = {
        { TASK_ID_SENSOR,    100u, 100u, 20u, 24, CRIT_HIGH },
        { TASK_ID_ALGORITHM, 200u, 200u, 30u, 26, CRIT_HIGH }
    };
    ads_params_t cfg = { 1u, 100u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u };
    ads_bridge_t bridge;
    const task_sched_ops_t *ops;
    ads_bridge_diag_t diag;
    load_stats_t prev_st;
    uint8_t has_prev = 0u;

    printf("-- B05 core-aligned completion & settled window --\n");
    memset(&bridge, 0, sizeof(bridge));
    CHECK(ads_bridge_init(&bridge, SCHED_FIFO, tasks, 2, &cfg) == OWL_OK, "B05 init");
    ops = ads_bridge_ops(&bridge);

    /* Job 1: normal completion (1 ms <= 20 ms budget) */
    CHECK(ops->on_task_ready(TASK_ID_SENSOR, ops->ctx) == OWL_OK, "B05 sensor ready");
    ops->on_task_done(TASK_ID_SENSOR, 1u, ops->ctx);

    /* Job 2: overrun (30 ms > 20 ms budget) */
    CHECK(ops->on_task_ready(TASK_ID_SENSOR, ops->ctx) == OWL_OK, "B05 sensor overrun ready");
    ops->on_task_done(TASK_ID_SENSOR, 30u, ops->ctx);

    CHECK(ads_bridge_get_diag(&bridge, &diag) == OWL_OK, "B05 get diag");
    CHECK(diag.callbacks_done == 2u, "B05 callbacks_done == 2");
    CHECK(diag.completed == 1u, "B05 core completed == 1 (excludes overrun)");
    CHECK(diag.overruns >= 1u, "B05 overrun recorded");

    /* Trigger feedback window settlement and verify last_window is preserved */
    osal_sleep_ms(115u);
    CHECK(ops->on_task_ready(TASK_ID_ALGORITHM, ops->ctx) == OWL_OK, "B05 algo ready triggers window");
    ops->on_task_done(TASK_ID_ALGORITHM, 1u, ops->ctx);
    CHECK(ads_bridge_get_last_window(&bridge, &prev_st, &has_prev) == OWL_OK && has_prev == 1u,
          "B05 last_window preserved after feedback");
    CHECK(prev_st.overrun_jobs >= 1u, "B05 last_window retains overrun_jobs");

    ads_bridge_deinit(&bridge);
}

static void test_m1_positional_compat(void)
{
    /* Four-element positional initializer from M1 contract must compile & keep ctx aligned. */
    static int dummy_ctx = 42;
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#endif
    task_sched_ops_t m1_ops = { "m1", NULL, NULL, &dummy_ctx };
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
    printf("-- B06 M1 positional init compatibility --\n");
    CHECK(m1_ops.ctx == &dummy_ctx && m1_ops.get_period_ms == NULL,
          "B06 4-element positional init preserves ctx and NULL get_period_ms");
}

static void test_boundaries(void)
{
    ads_bridge_t bridge;
    load_stats_t st;
    printf("-- B03 boundaries & shared bus lock --\n");
    memset(&bridge, 0, sizeof(bridge));
    CHECK(ads_bridge_init(NULL, SCHED_ADS, NULL, 0, NULL) == OWL_ERR_PARAM,
          "B03 null init -> PARAM");
    CHECK(ads_bridge_get_stats(&bridge, &st) == OWL_ERR_STATE,
          "B03 uninit get_stats -> STATE");
    CHECK(owl_shared_state_init() == OWL_OK, "B03 shared init");
    CHECK(owl_shared_bus_lock(10u) == OWL_OK, "B03 bus lock");
    CHECK(owl_shared_bus_unlock() == OWL_OK, "B03 bus unlock");
    owl_shared_state_deinit();
}

static void check_waiting_miss_policy(sched_policy_t pol, const char *label)
{
    static const ads_task_param_t tasks[2] = {
        { TASK_ID_SENSOR,    200u, 200u, 80u, 24, CRIT_HIGH }, /* holder */
        { TASK_ID_ALGORITHM, 100u,  15u, 10u, 26, CRIT_HIGH }  /* short deadline waiter */
    };
    ads_params_t cfg = { 1u, 10000u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u };
    ads_bridge_t bridge;
    const task_sched_ops_t *ops;
    osal_mutex_t *log_lock = osal_mutex_create();
    uint16_t order[2] = { 0u, 0u };
    int order_len = 0;
    waiter_ctx_t w;
    osal_thread_t *t;
    ads_bridge_diag_t diag;
    char msg[96];

    memset(&bridge, 0, sizeof(bridge));
    CHECK(ads_bridge_init(&bridge, pol, tasks, 2, &cfg) == OWL_OK, label);
    ops = ads_bridge_ops(&bridge);

    CHECK(ops->on_task_ready(TASK_ID_SENSOR, ops->ctx) == OWL_OK, "B07 holder acquires slot");

    memset(&w, 0, sizeof(w));
    w.ops = ops; w.task_id = TASK_ID_ALGORITHM; w.log_lock = log_lock;
    w.order = order; w.order_len = &order_len; w.exec_ms = 2u;
    w.rc = 123;

    t = osal_thread_create("w_miss", waiter_thread_entry, &w, 4096u, 16);
    (void)osal_thread_start(t);
    osal_sleep_ms(35u); /* exceed Algorithm's 15 ms deadline while Sensor holds slot */

    ops->on_task_done(TASK_ID_SENSOR, 35u, ops->ctx);

    /* Must return cleanly WITHOUT calling ads_bridge_shutdown(). */
    CHECK(osal_thread_join(t, 2000u) == OWL_OK, "B07 expired waiter returns without shutdown");
    snprintf(msg, sizeof(msg), "B07 %s expired waiter rc=TIMEOUT got %d", label, w.rc);
    CHECK(w.rc == OWL_ERR_TIMEOUT, msg);

    CHECK(ads_bridge_get_diag(&bridge, &diag) == OWL_OK &&
          diag.misses >= 1u && diag.expired_waiters >= 1u,
          "B07 miss and expired_waiters counted");

    /* Next period recovery: Algorithm must be able to acquire and complete cleanly. */
    CHECK(ops->on_task_ready(TASK_ID_ALGORITHM, ops->ctx) == OWL_OK,
          "B07 next-period release succeeds after miss");
    ops->on_task_done(TASK_ID_ALGORITHM, 1u, ops->ctx);
    CHECK(ads_bridge_get_diag(&bridge, &diag) == OWL_OK && diag.completed >= 1u,
          "B07 next-period completion counted");

    ads_bridge_deinit(&bridge);
    osal_mutex_destroy(log_lock);
}

static void test_waiting_miss_recovery(void)
{
    printf("-- B07 waiting miss reject & next-period recovery --\n");
    check_waiting_miss_policy(SCHED_FIFO,       "FIFO");
    check_waiting_miss_policy(SCHED_FIXED_PRIO, "FIXED_PRIO");
    check_waiting_miss_policy(SCHED_EDF,        "EDF");
    check_waiting_miss_policy(SCHED_ADS,        "ADS");
}

static void test_bounded_wait_fault_recovery(void)
{
    static const ads_task_param_t tasks[2] = {
        { TASK_ID_SENSOR,    200u, 200u, 80u, 24, CRIT_HIGH },
        { TASK_ID_ALGORITHM, 200u, 200u, 40u, 26, CRIT_HIGH }
    };
    ads_params_t cfg = { 1u, 10000u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u };
    ads_bridge_t bridge;
    const task_sched_ops_t *ops;
    osal_mutex_t *log_lock = osal_mutex_create();
    uint16_t order[2] = { 0u, 0u };
    int order_len = 0;
    waiter_ctx_t w;
    osal_thread_t *t;
    ads_bridge_diag_t diag;

    printf("-- B08 bounded-wait recovery on undelivered REJECT/GO/STOP --\n");

    /* Case 1: undelivered PERMIT_REJECT (simulates queue_send failure) */
    memset(&bridge, 0, sizeof(bridge));
    CHECK(ads_bridge_init(&bridge, SCHED_ADS, tasks, 2, &cfg) == OWL_OK, "B08 init reject");
    ops = ads_bridge_ops(&bridge);
    CHECK(ops->on_task_ready(TASK_ID_SENSOR, ops->ctx) == OWL_OK, "B08 holder lock");
    memset(&w, 0, sizeof(w));
    w.ops = ops; w.task_id = TASK_ID_ALGORITHM; w.log_lock = log_lock;
    w.order = order; w.order_len = &order_len; w.exec_ms = 2u; w.rc = 123;
    t = osal_thread_create("w_rej_f", waiter_thread_entry, &w, 4096u, 16);
    (void)osal_thread_start(t);
    osal_sleep_ms(15u);
    CHECK(osal_mutex_lock(bridge.lock, OSAL_WAIT_FOREVER) == OWL_OK, "B08 lock rej");
    bridge.pending_reject[1] = 1u; /* simulate failed PERMIT_REJECT enqueue */
    (void)osal_mutex_unlock(bridge.lock);
    CHECK(osal_thread_join(t, 1000u) == OWL_OK && w.rc == OWL_ERR_TIMEOUT,
          "B08 undelivered REJECT wakes via bounded wait");
    CHECK(ads_bridge_get_diag(&bridge, &diag) == OWL_OK && diag.expired_waiters == 1u,
          "B08 expired_waiters counted on fallback");
    ops->on_task_done(TASK_ID_SENSOR, 20u, ops->ctx);
    ads_bridge_deinit(&bridge);

    /* Case 2: undelivered PERMIT_GO (simulates queue_send failure) */
    memset(&bridge, 0, sizeof(bridge));
    CHECK(ads_bridge_init(&bridge, SCHED_ADS, tasks, 2, &cfg) == OWL_OK, "B08 init go");
    ops = ads_bridge_ops(&bridge);
    CHECK(ops->on_task_ready(TASK_ID_SENSOR, ops->ctx) == OWL_OK, "B08 holder lock go");
    memset(&w, 0, sizeof(w));
    w.ops = ops; w.task_id = TASK_ID_ALGORITHM; w.log_lock = log_lock;
    w.order = order; w.order_len = &order_len; w.exec_ms = 2u; w.rc = 123;
    t = osal_thread_create("w_go_f", waiter_thread_entry, &w, 4096u, 16);
    (void)osal_thread_start(t);
    osal_sleep_ms(15u);
    CHECK(osal_mutex_lock(bridge.lock, OSAL_WAIT_FOREVER) == OWL_OK, "B08 lock go");
    bridge.active_task_id = TASK_ID_ALGORITHM;
    bridge.pending_go[1] = 1u; /* simulate failed PERMIT_GO enqueue */
    (void)osal_mutex_unlock(bridge.lock);
    CHECK(osal_thread_join(t, 1000u) == OWL_OK && w.rc == OWL_OK,
          "B08 undelivered GO wakes via bounded wait");
    CHECK(ads_bridge_get_diag(&bridge, &diag) == OWL_OK && diag.admitted >= 2u,
          "B08 admitted counted on fallback");
    ads_bridge_deinit(&bridge);

    /* Case 3: undelivered PERMIT_STOP (simulates queue_send failure during shutdown) */
    memset(&bridge, 0, sizeof(bridge));
    CHECK(ads_bridge_init(&bridge, SCHED_ADS, tasks, 2, &cfg) == OWL_OK, "B08 init stop");
    ops = ads_bridge_ops(&bridge);
    CHECK(ops->on_task_ready(TASK_ID_SENSOR, ops->ctx) == OWL_OK, "B08 holder lock stop");
    memset(&w, 0, sizeof(w));
    w.ops = ops; w.task_id = TASK_ID_ALGORITHM; w.log_lock = log_lock;
    w.order = order; w.order_len = &order_len; w.exec_ms = 2u; w.rc = 123;
    t = osal_thread_create("w_stp_f", waiter_thread_entry, &w, 4096u, 16);
    (void)osal_thread_start(t);
    osal_sleep_ms(15u);
    CHECK(osal_mutex_lock(bridge.lock, OSAL_WAIT_FOREVER) == OWL_OK, "B08 lock stop");
    bridge.stopping = 1u; /* simulate stopping without delivered PERMIT_STOP */
    (void)osal_mutex_unlock(bridge.lock);
    CHECK(osal_thread_join(t, 1000u) == OWL_OK && w.rc == OWL_ERR_STATE,
          "B08 undelivered STOP wakes via bounded wait");
    ads_bridge_deinit(&bridge);
    CHECK(bridge.initialized == 0u, "B08 deinit cleans up after waiter exits");

    osal_mutex_destroy(log_lock);
}

int main(void)
{
    test_nine_threads_with_ads();
    test_overload_suppression_and_period_sync();
    test_four_policy_execution_order();
    test_completion_and_window_accounting();
    test_waiting_miss_recovery();
    test_bounded_wait_fault_recovery();
    test_m1_positional_compat();
    test_boundaries();
    printf("ads_bridge checks=%u failures=%u\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

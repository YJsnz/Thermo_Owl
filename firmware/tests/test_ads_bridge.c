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
    CHECK(task_runtime_stop_all(&eres) == OWL_OK && eres.stopped == TASK_ID_COUNT,
          "B01 stop all 9 threads in reverse topo order");

    CHECK(ads_bridge_get_diag(&bridge, &diag) == OWL_OK, "B01 get bridge diag");
    CHECK(diag.admitted >= 9u && diag.completed >= 9u, "B01 all 9 threads admitted & completed");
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

int main(void)
{
    test_nine_threads_with_ads();
    test_overload_suppression_and_period_sync();
    test_boundaries();
    printf("ads_bridge checks=%u failures=%u\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

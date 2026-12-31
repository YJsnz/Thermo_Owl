/**
 * @file    sched_bringup.c
 * @brief   Thermo_Owl 九线程 ADS 调度上板启动工程（BearPi-HM_Nano / Hi3861）。
 *
 * 说明：
 *   - 支持通过编译宏 THERMO_OWL_SCHED_POLICY 切换策略（默认 SCHED_ADS，
 *     可选 SCHED_FIFO / SCHED_FIXED_PRIO / SCHED_EDF）。
 *   - SensorTask 当前使用周期仿真数据写入 owl_shared_state，便于无外设接线时先
 *     完成九线程调度与串口统计验收；硬件接线后可直接替换 sensor_task_entry。
 */
#include <stdio.h>
#include <string.h>
#include "osal.h"
#include "scheduler.h"
#include "task_manager.h"
#include "task_config.h"
#include "task_runtime.h"
#include "ads_bridge.h"
#include "owl_shared_state.h"

#ifdef THERMO_OWL_OPENHARMONY
#include "ohos_init.h"
#endif

#ifndef THERMO_OWL_SCHED_POLICY
#define THERMO_OWL_SCHED_POLICY SCHED_ADS
#endif

static ads_bridge_t g_bridge;
static volatile uint32_t g_sensor_seq = 0u;

static const ads_task_param_t k_s2_tasks[TASK_ID_COUNT] = {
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

static void sensor_task_entry(void *arg)
{
    owl_sensor_snapshot_t snap;
    (void)arg;
    memset(&snap, 0, sizeof(snap));
    snap.seq = ++g_sensor_seq;
    snap.ts_ms = osal_time_now_ms();
    /* 仿真温度在 24.0~26.0°C 区间缓慢波动，待接线后替换为真实 DHT11/BH1750 采集 */
    snap.temp_mc = 24000 + (int32_t)((snap.seq % 200u) * 10u);
    snap.rh_permil = 500u;
    snap.lux = 300u;
    snap.valid = 1u;
    (void)owl_shared_write_sensor(&snap);
}

static void algorithm_task_entry(void *arg)
{
    owl_sensor_snapshot_t snap;
    owl_algo_snapshot_t algo;
    (void)arg;
    if (owl_shared_read_sensor(&snap) == OWL_OK && snap.valid) {
        memset(&algo, 0, sizeof(algo));
        algo.seq = snap.seq;
        algo.ts_ms = osal_time_now_ms();
        algo.filtered_temp_mc = snap.temp_mc;
        algo.trend_mc_per_s = 0;
        algo.anomaly = 0u;
        algo.valid = 1u;
        (void)owl_shared_write_algo(&algo);
    }
}

static void idle_task_entry(void *arg)
{
    (void)arg;
}

static void monitor_task_entry(void *arg)
{
    ads_bridge_diag_t diag;
    load_stats_t st;
    owl_algo_snapshot_t algo;
    (void)arg;
    if (ads_bridge_get_diag(&g_bridge, &diag) == OWL_OK &&
        ads_bridge_get_stats(&g_bridge, &st) == OWL_OK) {
        (void)owl_shared_read_algo(&algo);
        osal_log(OWL_LOG_INFO, "sched",
                 "win=%lu adm=%lu rej=%lu cmp=%lu miss=%lu ovr=%lu util=%lu temp_mc=%ld",
                 (unsigned long)diag.feedback_windows,
                 (unsigned long)diag.admitted,
                 (unsigned long)diag.rejected,
                 (unsigned long)diag.completed,
                 (unsigned long)st.miss_jobs,
                 (unsigned long)st.overrun_jobs,
                 (unsigned long)st.utilization_pm,
                 (long)algo.filtered_temp_mc);
    }
}

int thermo_owl_sched_bringup_start(void)
{
    task_runtime_start_result_t sres;
    int i;
    int rc;

    if (osal_init() != OWL_OK) return OWL_ERR_STATE;
    if (owl_shared_state_init() != OWL_OK) return OWL_ERR_STATE;
    if (task_manager_init() != OWL_OK) return OWL_ERR_STATE;

    rc = ads_bridge_init(&g_bridge, THERMO_OWL_SCHED_POLICY,
                         k_s2_tasks, TASK_ID_COUNT, NULL);
    if (rc != OWL_OK) return rc;

    rc = task_manager_set_scheduler(ads_bridge_ops(&g_bridge));
    if (rc != OWL_OK) return rc;

    task_config_reset_entries();
    for (i = 1; i <= TASK_ID_COUNT; ++i) {
        (void)task_config_set_entry((task_id_t)i, idle_task_entry, NULL);
    }
    (void)task_config_set_entry(TASK_ID_SENSOR, sensor_task_entry, NULL);
    (void)task_config_set_entry(TASK_ID_ALGORITHM, algorithm_task_entry, NULL);
    (void)task_config_set_entry(TASK_ID_MONITOR, monitor_task_entry, NULL);

    if (task_config_register_all() != TASK_ID_COUNT) return OWL_ERR_STATE;
    if (task_runtime_deps_load_default() != OWL_OK) return OWL_ERR_STATE;
    if (task_runtime_start_all(&sres) != OWL_OK) return OWL_ERR_STATE;

    osal_log(OWL_LOG_INFO, "sched", "nine-thread bringup started (%d tasks)", sres.started);
    return OWL_OK;
}

void thermo_owl_sched_bringup_stop(void)
{
    task_runtime_stop_result_t eres;
    (void)task_runtime_stop_all(&eres);
    (void)task_manager_set_scheduler(NULL);
    ads_bridge_deinit(&g_bridge);
    (void)task_manager_deinit();
    owl_shared_state_deinit();
    task_config_reset_entries();
}

#ifdef THERMO_OWL_OPENHARMONY
static void ThermoOwlSchedBringup(void)
{
    if (thermo_owl_sched_bringup_start() != OWL_OK) {
        printf("[Thermo_Owl] nine-thread ADS bringup failed\n");
    }
}

APP_FEATURE_INIT(ThermoOwlSchedBringup);
#endif

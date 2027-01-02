/**
 * @file    sched_bringup.c
 * @brief   Thermo_Owl 九线程 ADS 调度上板启动工程（BearPi-HM_Nano / Hi3861）。
 *
 * 说明：
 *   - 支持通过编译宏 THERMO_OWL_SCHED_POLICY 切换策略（默认 SCHED_ADS，
 *     可选 SCHED_FIFO / SCHED_FIXED_PRIO / SCHED_EDF）。
 *   - ads_bridge 通过每任务许可队列将真实执行顺序与 pick_next() 对齐；
 *     当前粒度为单次完整回调（非函数内抢占），exec_ms 为壁钟耗时。
 *   - Monitor 输出区分累计事件、上一已结算窗口和当前窗口配置预算利用率。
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

#ifdef THERMO_OWL_ENABLE_NET
#include "net_provision_cfg.h"
#include "mqtt_v1_codec.h"
#include "hi3861_wifi_mqtt.h"
#endif

#ifndef THERMO_OWL_SCHED_POLICY
#define THERMO_OWL_SCHED_POLICY SCHED_ADS
#endif

static ads_bridge_t g_bridge;
static volatile uint32_t g_sensor_seq = 0u;
static int g_bringup_running = 0;

static const ads_task_param_t k_s2_tasks[TASK_ID_COUNT] = {
    { TASK_ID_SENSOR,    100u,  100u,  20u, 24, CRIT_HIGH },
    { TASK_ID_ALGORITHM, 200u,  200u,  30u, 26, CRIT_HIGH },
    { TASK_ID_GIMBAL,    100u,  100u,  10u, 22, CRIT_MID  },
    { TASK_ID_OLED,      200u,  200u,  20u, 18, CRIT_MID  },
    { TASK_ID_TFT,       500u,  500u,  40u, 14, CRIT_LOW  },
    { TASK_ID_INPUT,     100u,  100u,   6u, 20, CRIT_MID  },
    { TASK_ID_NETWORK,   1000u, 1000u, 30u, 16, CRIT_MID  },
    { TASK_ID_SCHEDULER, 50u,   50u,    6u, 30, CRIT_HIGH },
    { TASK_ID_MONITOR,   1000u, 1000u, 10u,  8, CRIT_LOW  },
};

static void sensor_task_entry(void *arg)
{
    owl_sensor_snapshot_t snap;
    (void)arg;
    memset(&snap, 0, sizeof(snap));
    snap.seq = ++g_sensor_seq;
    snap.ts_ms = osal_time_now_ms();
    /* 周期仿真温度（24.0~26.0°C），硬件接线完成后可替换为 DHT11/BH1750 驱动。 */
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

#ifdef THERMO_OWL_ENABLE_NET
static owl_net_config_t g_net_cfg;
static int g_net_state = 0; /* 0=init, 1=wifi_ok, 2=mqtt_ok */
static uint32_t g_mqtt_seq = 1u;
static uint32_t g_ping_ticks = 0u;

static void network_task_entry(void *arg)
{
    (void)arg;
    if (g_net_state == 0) {
        if (owl_hi3861_net_load_config(&g_net_cfg) != 0) {
            osal_log(OWL_LOG_INFO, "net", "no saved wifi config; starting SoftAP %s", OWL_NET_DEFAULT_AP_SSID);
            if (owl_hi3861_net_start_softap_portal(&g_net_cfg, &g_net_cfg) != 0) {
                return;
            }
        }
        if (owl_hi3861_net_connect_sta(&g_net_cfg) == 0) {
            osal_log(OWL_LOG_INFO, "net", "STA connected to %s", g_net_cfg.ssid);
            g_net_state = 1;
        }
        return;
    }

    if (g_net_state == 1) {
        if (owl_hi3861_mqtt_connect(&g_net_cfg) == 0) {
            osal_log(OWL_LOG_INFO, "net", "MQTT connected %s:%u", g_net_cfg.broker_host, (unsigned)g_net_cfg.broker_port);
            g_net_state = 2;
            g_ping_ticks = 0u;
        }
        return;
    }

    owl_sensor_snapshot_t snap;
    if (owl_shared_read_sensor(&snap) == OWL_OK && snap.valid) {
        char topic[96];
        char json[256];
        uint32_t now_ms = osal_time_now_ms();
        int tlen = snprintf(topic, sizeof(topic), "ts/v1/%s/env", g_net_cfg.device_id);
        if (tlen > 0 && (size_t)tlen < sizeof(topic)) {
            int jlen = owl_mqtt_format_env_json(
                json, sizeof(json), g_net_cfg.device_id, "hi3861-boot",
                g_mqtt_seq++, now_ms, "air_temperature", snap.temp_mc / 10, "centi_celsius", 0u);
            if (jlen > 0 && owl_hi3861_mqtt_publish(topic, json, (size_t)jlen, 1u) != 0) {
                owl_hi3861_mqtt_close();
                g_net_state = 1;
                return;
            }
            jlen = owl_mqtt_format_env_json(
                json, sizeof(json), g_net_cfg.device_id, "hi3861-boot",
                g_mqtt_seq++, now_ms, "humidity", (int32_t)(snap.rh_permil / 10u), "percent_rh", 0u);
            if (jlen > 0 && owl_hi3861_mqtt_publish(topic, json, (size_t)jlen, 1u) != 0) {
                owl_hi3861_mqtt_close();
                g_net_state = 1;
                return;
            }
            jlen = owl_mqtt_format_env_json(
                json, sizeof(json), g_net_cfg.device_id, "hi3861-boot",
                g_mqtt_seq++, now_ms, "illuminance", (int32_t)snap.lux, "lux", 0u);
            if (jlen > 0 && owl_hi3861_mqtt_publish(topic, json, (size_t)jlen, 1u) != 0) {
                owl_hi3861_mqtt_close();
                g_net_state = 1;
                return;
            }
        }
    }

    if (++g_ping_ticks >= 15u) {
        g_ping_ticks = 0u;
        owl_hi3861_mqtt_ping();
    }
}
#else
static void network_task_entry(void *arg)
{
    (void)arg;
}
#endif

static void monitor_task_entry(void *arg)
{
    ads_bridge_diag_t diag;
    load_stats_t cur_st;
    load_stats_t prev_st;
    uint8_t has_prev = 0u;
    owl_algo_snapshot_t algo;
    (void)arg;
    memset(&algo, 0, sizeof(algo));
    if (ads_bridge_get_diag(&g_bridge, &diag) == OWL_OK &&
        ads_bridge_get_stats(&g_bridge, &cur_st) == OWL_OK) {
        (void)ads_bridge_get_last_window(&g_bridge, &prev_st, &has_prev);
        (void)owl_shared_read_algo(&algo);
        osal_log(OWL_LOG_INFO, "sched",
                 "win=%lu adm=%lu rej=%lu cb=%lu cmp=%lu miss=%lu ovr=%lu "
                 "p_miss=%lu p_ovr=%lu c_miss=%lu c_ovr=%lu cfg_util_pm=%lu temp_mc=%ld",
                 (unsigned long)diag.feedback_windows,
                 (unsigned long)diag.admitted,
                 (unsigned long)diag.rejected,
                 (unsigned long)diag.callbacks_done,
                 (unsigned long)diag.completed,
                 (unsigned long)diag.misses,
                 (unsigned long)diag.overruns,
                 (unsigned long)(has_prev ? prev_st.miss_jobs : 0u),
                 (unsigned long)(has_prev ? prev_st.overrun_jobs : 0u),
                 (unsigned long)cur_st.miss_jobs,
                 (unsigned long)cur_st.overrun_jobs,
                 (unsigned long)cur_st.utilization_pm,
                 (long)algo.filtered_temp_mc);
    }
}

static void rollback_before_start(int tm_inited, int bridge_inited,
                                  int shared_inited, int sched_bound)
{
    if (sched_bound) (void)task_manager_set_scheduler(NULL);
    if (bridge_inited) ads_bridge_deinit(&g_bridge);
    if (tm_inited) (void)task_manager_deinit();
    if (shared_inited) owl_shared_state_deinit();
    task_config_reset_entries();
}

int thermo_owl_sched_bringup_start(void)
{
    task_runtime_start_result_t sres;
    task_runtime_stop_result_t eres;
    int shared_inited = 0;
    int tm_inited = 0;
    int bridge_inited = 0;
    int sched_bound = 0;
    int i;
    int rc;

    if (g_bringup_running) return OWL_ERR_STATE;

    rc = osal_init();
    if (rc != OWL_OK) return rc;

    rc = owl_shared_state_init();
    if (rc != OWL_OK) return rc;
    shared_inited = 1;

    rc = task_manager_init();
    if (rc != OWL_OK) {
        rollback_before_start(0, 0, shared_inited, 0);
        return rc;
    }
    tm_inited = 1;

    rc = ads_bridge_init(&g_bridge, THERMO_OWL_SCHED_POLICY,
                         k_s2_tasks, TASK_ID_COUNT, NULL);
    if (rc != OWL_OK) {
        rollback_before_start(tm_inited, 0, shared_inited, 0);
        return rc;
    }
    bridge_inited = 1;

    rc = task_manager_set_scheduler(ads_bridge_ops(&g_bridge));
    if (rc != OWL_OK) {
        rollback_before_start(tm_inited, bridge_inited, shared_inited, 0);
        return rc;
    }
    sched_bound = 1;

    task_config_reset_entries();
    for (i = 1; i <= TASK_ID_COUNT; ++i) {
        (void)task_config_set_entry((task_id_t)i, idle_task_entry, NULL);
    }
    (void)task_config_set_entry(TASK_ID_SENSOR, sensor_task_entry, NULL);
    (void)task_config_set_entry(TASK_ID_ALGORITHM, algorithm_task_entry, NULL);
    (void)task_config_set_entry(TASK_ID_NETWORK, network_task_entry, NULL);
    (void)task_config_set_entry(TASK_ID_MONITOR, monitor_task_entry, NULL);

    if (task_config_register_all() != TASK_ID_COUNT) {
        rollback_before_start(tm_inited, bridge_inited, shared_inited, sched_bound);
        return OWL_ERR_STATE;
    }
    rc = task_runtime_deps_load_default();
    if (rc != OWL_OK) {
        rollback_before_start(tm_inited, bridge_inited, shared_inited, sched_bound);
        return rc;
    }
    rc = task_runtime_start_all(&sres);
    if (rc != OWL_OK) {
        /* 仅当所有已启动线程确实退出后才释放桥接与共享锁。 */
        ads_bridge_shutdown(&g_bridge);
        if (task_runtime_stop_all(&eres) == OWL_OK && eres.failed_id == 0) {
            rollback_before_start(tm_inited, bridge_inited, shared_inited, sched_bound);
        } else {
            g_bringup_running = 1;
        }
        return rc;
    }

    g_bringup_running = 1;
    osal_log(OWL_LOG_INFO, "sched", "nine-thread bringup started (%d tasks)", sres.started);
    return OWL_OK;
}

int thermo_owl_sched_bringup_stop(void)
{
    task_runtime_stop_result_t eres;
    int rc;

    if (!g_bringup_running) return OWL_OK;

    ads_bridge_shutdown(&g_bridge);
    memset(&eres, 0, sizeof(eres));
    rc = task_runtime_stop_all(&eres);
    if (rc != OWL_OK || eres.failed_id != 0) {
        /* 存在未能确认退出的线程：保留 bridge/共享锁，避免悬空访问。 */
        return (rc != OWL_OK) ? rc : OWL_ERR_TIMEOUT;
    }

    (void)task_manager_set_scheduler(NULL);
    ads_bridge_deinit(&g_bridge);
    (void)task_manager_deinit();
    owl_shared_state_deinit();
    task_config_reset_entries();
    g_bringup_running = 0;
    return OWL_OK;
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

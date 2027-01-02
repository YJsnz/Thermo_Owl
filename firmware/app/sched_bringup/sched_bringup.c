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
#include "cmsis_os2.h"
#include "wifiiot_gpio.h"
#include "wifiiot_gpio_ex.h"
#include "wifiiot_i2c.h"
#include "wifiiot_uart.h"
#include "hi_time.h"
#include "hi_isr.h"
#include "oled_i2c.h"
#include "ssd1309.h"
#include "bh1750.h"
#include "dht11.h"
#include "temperature_history.h"
#include "oled_curve.h"
#include "kalman_temp.h"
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
static volatile uint32_t g_dht_seq = 0u;
static volatile uint32_t g_bh_seq = 0u;
static volatile uint32_t g_last_algo_dht_seq = 0u;
static volatile uint32_t g_os_trace_seq = 0u;
static volatile uint32_t g_sensor_inst = 0u;
static volatile uint32_t g_monitor_inst = 0u;
static int g_bringup_running = 0;
static volatile int g_compact_running = 0;
static volatile int g_compact_stop_req = 0;

static void record_os_trace(const char *task_name, uint32_t instance,
                            uint32_t release_ms, uint32_t start_ms,
                            uint32_t finish_ms, uint32_t due_ms,
                            uint32_t budget_ms, const char *reason)
{
    owl_os_trace_snapshot_t tr;
    if (start_ms < release_ms) start_ms = release_ms;
    if (finish_ms < start_ms) finish_ms = start_ms;
    if (due_ms < release_ms) due_ms = release_ms + budget_ms;
    memset(&tr, 0, sizeof(tr));
    tr.seq = ++g_os_trace_seq;
    tr.instance = instance;
    tr.release_ms = release_ms;
    tr.start_ms = start_ms;
    tr.finish_ms = finish_ms;
    tr.due_ms = due_ms;
    tr.wait_ms = start_ms - release_ms;
    tr.budget_ms = budget_ms;
    strncpy(tr.task, task_name, sizeof(tr.task) - 1u);
    strncpy(tr.reason, reason, sizeof(tr.reason) - 1u);
    tr.valid = 1u;
    (void)owl_shared_write_os_trace(&tr);
}

#ifdef THERMO_OWL_OPENHARMONY
extern void LOS_GetCpuCycle(uint32_t *cntHi, uint32_t *cntLo);
extern uint32_t g_osSysClock;

static OwlTemperatureHistory g_history;
static OwlSsd1309 g_display;
static OwlBh1750 g_bh;
static OwlDht11 g_dht;
static OwlKalmanTemp g_kalman;
static uint8_t g_frame[OWL_OLED_BYTES];
static owl_sensor_snapshot_t g_sensor_cache;
static uint32_t g_tick_hz = 100u;
static uint32_t g_cycles_per_us = 40u;
static uint32_t g_dht_base_lo = 0u;
static hi_u32 g_dht_int_val = 0u;
static int g_dht_int_locked = 0;
static int g_hw_ready = 0;
static int g_oled_ready = 0;
static int g_uart_ready = 0;
static uint8_t g_bh_addr = OWL_BH1750_ADDR_LOW;
static uint32_t g_uart_seq = 0u;
static uint32_t g_oled_ticks = 0u;
static uint32_t g_oled_seconds = OWL_SAMPLE_SECONDS;
static uint32_t g_last_ping_ms = 0u;

static int BhI2cWrite(void *ctx, uint8_t addr7, const uint8_t *data, size_t len)
{
    (void)ctx;
    WifiIotI2cData d;
    memset(&d, 0, sizeof(d));
    d.sendBuf = (unsigned char *)data;
    d.sendLen = (unsigned int)len;
    return I2cWrite(WIFI_IOT_I2C_IDX_1, (unsigned short)((addr7 << 1) | 0x00u), &d) == 0 ? 0 : -1;
}

static int BhI2cRead(void *ctx, uint8_t addr7, uint8_t *data, size_t len)
{
    (void)ctx;
    WifiIotI2cData d;
    memset(&d, 0, sizeof(d));
    d.receiveBuf = (unsigned char *)data;
    d.receiveLen = (unsigned int)len;
    return I2cRead(WIFI_IOT_I2C_IDX_1, (unsigned short)((addr7 << 1) | 0x01u), &d) == 0 ? 0 : -1;
}

static void DhtSetOutputLow(void *ctx)
{
    (void)ctx;
    GpioSetDir(WIFI_IOT_GPIO_IDX_7, WIFI_IOT_GPIO_DIR_OUT);
    GpioSetOutputVal(WIFI_IOT_GPIO_IDX_7, WIFI_IOT_GPIO_VALUE0);
}

static void DhtSetInputPullup(void *ctx)
{
    (void)ctx;
    GpioSetDir(WIFI_IOT_GPIO_IDX_7, WIFI_IOT_GPIO_DIR_IN);
}

static int DhtReadPin(void *ctx)
{
    (void)ctx;
    WifiIotGpioValue v = WIFI_IOT_GPIO_VALUE0;
    return GpioGetInputVal(WIFI_IOT_GPIO_IDX_7, &v) == 0 ? (int)v : -1;
}

static void DhtDelayMs(void *ctx, uint32_t ms)
{
    (void)ctx;
    uint32_t ticks = (ms * g_tick_hz + 999u) / 1000u + 1u;
    (void)osDelay(ticks);
    if (!g_dht_int_locked) {
        g_dht_int_val = hi_int_lock();
        g_dht_int_locked = 1;
        uint32_t hi = 0u, lo = 0u;
        LOS_GetCpuCycle(&hi, &lo);
        g_dht_base_lo = lo;
    }
}

static uint32_t DhtNowUs(void *ctx)
{
    (void)ctx;
    uint32_t hi = 0u, lo = 0u;
    LOS_GetCpuCycle(&hi, &lo);
    return (uint32_t)(lo - g_dht_base_lo) / g_cycles_per_us;
}

static int StartOledDisplay(void)
{
    int ok = 0;
    if (owl_shared_bus_lock(50u) != OWL_OK) return -1;
#if OWL_OLED_EXTERNAL_RESET
    if (OwlOledResetLevel(0) == 0 && osDelay(2u) == osOK &&
        OwlOledResetLevel(1) == 0 && osDelay(3u) == osOK) {
        ok = (OwlSsd1309Init(&g_display, OwlOledBusWrite, NULL) == 0);
    }
#else
    (void)osDelay(5u);
    ok = (OwlSsd1309Init(&g_display, OwlOledBusWrite, NULL) == 0);
#endif
    (void)owl_shared_bus_unlock();
    return ok ? 0 : -1;
}

static void hw_init_bearpi(void)
{
    if (g_hw_ready) return;
    g_tick_hz = osKernelGetTickFreq();
    if (g_tick_hz == 0u) g_tick_hz = 100u;
    if (g_osSysClock >= 1000000u) {
        g_cycles_per_us = g_osSysClock / 1000000u;
    }

    if (OwlOledBusInit() != 0) {
        printf("[Thermo_Owl][hw] I2C1 bus init failed\n");
    }

    IoSetFunc(WIFI_IOT_IO_NAME_GPIO_7, WIFI_IOT_IO_FUNC_GPIO_7_GPIO);
    IoSetPull(WIFI_IOT_IO_NAME_GPIO_7, WIFI_IOT_IO_PULL_UP);
    DhtSetInputPullup(NULL);

    IoSetFunc(WIFI_IOT_IO_NAME_GPIO_5, WIFI_IOT_IO_FUNC_GPIO_5_UART1_RXD);
    IoSetFunc(WIFI_IOT_IO_NAME_GPIO_6, WIFI_IOT_IO_FUNC_GPIO_6_UART1_TXD);
    WifiIotUartAttribute uattr = {
        .baudRate = 115200,
        .dataBits = 8,
        .stopBits = 1,
        .parity = 0,
    };
    if (UartInit(WIFI_IOT_UART_IDX_1, &uattr, NULL) == 0) {
        g_uart_ready = 1;
        printf("[LINK] UART1 ready (TX=IO06, RX=IO05, 115200)\n");
    } else {
        printf("[LINK] UART1 init failed\n");
    }

    static const OwlBh1750Hal bh_hal = {
        .i2c_write = BhI2cWrite,
        .i2c_read = BhI2cRead,
        .ctx = NULL,
    };
    static const OwlDht11Hal dht_hal = {
        .set_output_low = DhtSetOutputLow,
        .set_input_pullup = DhtSetInputPullup,
        .read_pin = DhtReadPin,
        .delay_ms = DhtDelayMs,
        .now_us = DhtNowUs,
        .ctx = NULL,
    };

    uint32_t due_ms = 0u;
    g_bh_addr = OWL_BH1750_ADDR_LOW;
    (void)OwlBh1750Init(&g_bh, &bh_hal, g_bh_addr, OWL_BH1750_ONE_TIME_HIGH_RES, 1u);
    if (owl_shared_bus_lock(50u) == OWL_OK) {
        if (OwlBh1750Start(&g_bh, osal_time_now_ms(), &due_ms) != OWL_BH1750_OK) {
            g_bh_addr = OWL_BH1750_ADDR_HIGH;
            (void)OwlBh1750Init(&g_bh, &bh_hal, g_bh_addr, OWL_BH1750_ONE_TIME_HIGH_RES, 1u);
        }
        (void)owl_shared_bus_unlock();
    }

    (void)OwlDht11Init(&g_dht, &dht_hal, 1u, OWL_DHT11_DEFAULT_MIN_INTERVAL_MS);
    (void)OwlDht11SetBitZeroMinUs(&g_dht, OWL_DHT11_HI3861_ZERO_MIN_US);

    OwlKalmanTempConfig kcfg;
    OwlKalmanTempConfigDefault(&kcfg);
    (void)OwlKalmanTempInit(&g_kalman, &kcfg);

    memset(&g_history, 0, sizeof(g_history));
    memset(&g_sensor_cache, 0, sizeof(g_sensor_cache));
    g_oled_ready = (StartOledDisplay() == 0);
    g_hw_ready = 1;
    printf("[Thermo_Owl][hw] ready oled=%s bh_addr=0x%02X dht_gpio=7 uart=%d sysclk=%lu\n",
           g_oled_ready ? "OK" : "ERR", (unsigned)g_bh_addr, g_uart_ready, (unsigned long)g_osSysClock);
}
#endif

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
    uint32_t start_ms = osal_time_now_ms();
    uint32_t inst = ++g_sensor_inst;
    (void)arg;
#ifdef THERMO_OWL_OPENHARMONY
    if (!g_hw_ready) return;
    uint32_t due_ms = 0u;
    int updated = 0;

    OwlSample t_samp, rh_samp, lux_samp;
    OwlDht11Reading dht_raw;
    memset(&t_samp, 0, sizeof(t_samp));
    memset(&rh_samp, 0, sizeof(rh_samp));
    memset(&lux_samp, 0, sizeof(lux_samp));
    memset(&dht_raw, 0, sizeof(dht_raw));

    OwlDht11Status dht_st = OwlDht11Read(&g_dht, start_ms, &t_samp, &rh_samp, &dht_raw);
    if (g_dht_int_locked) {
        hi_int_restore(g_dht_int_val);
        g_dht_int_locked = 0;
    }
    if (dht_st != OWL_DHT11_NOT_READY) {
        uint32_t dht_now = osal_time_now_ms();
        updated = 1;
        g_sensor_cache.dht_seq = ++g_dht_seq;
        g_sensor_cache.dht_ts_ms = dht_now;
        if (dht_st == OWL_DHT11_OK && dht_raw.flags == 0u) {
            g_sensor_cache.temp_mc = dht_raw.temp_centi_c * 10;
            g_sensor_cache.rh_permil = (dht_raw.rh_percent >= 0 ? (uint32_t)dht_raw.rh_percent : 0u) * 10u;
            g_sensor_cache.valid |= OWL_SENSOR_VALID_DHT;
            g_sensor_cache.dht_ever_valid = 1u;
        } else {
            g_sensor_cache.valid &= (uint8_t)(~OWL_SENSOR_VALID_DHT);
        }
    }

    if (owl_shared_bus_lock(30u) == OWL_OK) {
        if (!g_bh.pending) {
            (void)OwlBh1750Start(&g_bh, osal_time_now_ms(), &due_ms);
        } else {
            OwlBh1750Reading bh_raw;
            memset(&bh_raw, 0, sizeof(bh_raw));
            OwlBh1750Status bh_st = OwlBh1750Read(&g_bh, osal_time_now_ms(), &lux_samp, &bh_raw);
            if (bh_st == OWL_BH1750_OK) {
                g_sensor_cache.bh_seq = ++g_bh_seq;
                g_sensor_cache.bh_ts_ms = osal_time_now_ms();
                g_sensor_cache.lux = (bh_raw.lux >= 0) ? (uint32_t)bh_raw.lux : 0u;
                g_sensor_cache.valid |= OWL_SENSOR_VALID_BH;
                g_sensor_cache.bh_ever_valid = 1u;
                updated = 1;
            } else if (bh_st != OWL_BH1750_NOT_READY) {
                g_sensor_cache.bh_seq = ++g_bh_seq;
                g_sensor_cache.bh_ts_ms = osal_time_now_ms();
                g_sensor_cache.valid &= (uint8_t)(~OWL_SENSOR_VALID_BH);
                updated = 1;
            }
        }
        (void)owl_shared_bus_unlock();
    }

    uint32_t now_ms = osal_time_now_ms();
    if (updated) {
        g_sensor_cache.seq = ++g_sensor_seq;
        g_sensor_cache.ts_ms = now_ms;
        (void)owl_shared_write_sensor(&g_sensor_cache);
        record_os_trace(g_compact_running ? "compact_sensor" : "sensor", inst, start_ms, start_ms, now_ms,
                        start_ms + 100u, 20u,
                        (g_sensor_cache.valid & OWL_SENSOR_VALID_DHT) ? "ok" : "sensor_invalid");
    }

    if (g_uart_ready && (uint32_t)(now_ms - g_last_ping_ms) >= 2000u) {
        g_last_ping_ms = now_ms;
        int dht_ok = (g_sensor_cache.valid & OWL_SENSOR_VALID_DHT) != 0u;
        int bh_ok = (g_sensor_cache.valid & OWL_SENSOR_VALID_BH) != 0u;
        int32_t tc = dht_ok ? (g_sensor_cache.temp_mc / 10) : 0;
        const char *sign = tc < 0 ? "-" : "";
        int32_t abs_tc = tc < 0 ? -tc : tc;
        uint32_t rh = dht_ok ? (g_sensor_cache.rh_permil / 10u) : 0u;
        uint32_t lux = bh_ok ? g_sensor_cache.lux : 0u;
        const char *qstr = dht_ok ? "OK" : (g_sensor_cache.dht_ever_valid ? "STALE" : "INV");
        const char *lqstr = bh_ok ? "OK" : (g_sensor_cache.bh_ever_valid ? "STALE" : "INV");
        char ping_msg[128];
        int plen = snprintf(ping_msg, sizeof(ping_msg),
                            "PING %lu T=%s%ld.%02ld RH=%lu LUX=%lu Q=%s LQ=%s\n",
                            (unsigned long)(++g_uart_seq),
                            sign, (long)(abs_tc / 100), (long)(abs_tc % 100),
                            (unsigned long)rh,
                            (unsigned long)lux,
                            qstr,
                            lqstr);
        if (plen > 0) {
            (void)UartWrite(WIFI_IOT_UART_IDX_1, (unsigned char *)ping_msg, (unsigned int)plen);
            printf("[LINK][BEARPI_TX] %s", ping_msg);
        }
    }
#else
    owl_sensor_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    snap.seq = ++g_sensor_seq;
    snap.ts_ms = start_ms;
    snap.dht_seq = snap.seq;
    snap.dht_ts_ms = start_ms;
    snap.bh_seq = snap.seq;
    snap.bh_ts_ms = start_ms;
    snap.temp_mc = 24000 + (int32_t)((snap.seq % 200u) * 10u);
    snap.rh_permil = 500u;
    snap.lux = 300u;
    snap.valid = (uint8_t)(OWL_SENSOR_VALID_DHT | OWL_SENSOR_VALID_BH);
    snap.dht_ever_valid = 1u;
    snap.bh_ever_valid = 1u;
    (void)owl_shared_write_sensor(&snap);
    record_os_trace("sensor", inst, start_ms, start_ms, osal_time_now_ms(),
                    start_ms + 100u, 20u, "ok");
#endif
}

static void algorithm_task_entry(void *arg)
{
    owl_sensor_snapshot_t snap;
    owl_algo_snapshot_t algo;
    (void)arg;
    if (owl_shared_read_sensor(&snap) != OWL_OK) return;
    if ((snap.valid & OWL_SENSOR_VALID_DHT) == 0u) {
        /* Propagate invalid DHT state instead of leaving stale valid algo snapshot. */
        memset(&algo, 0, sizeof(algo));
        algo.seq = snap.dht_seq;
        algo.ts_ms = osal_time_now_ms();
        algo.valid = 0u;
        (void)owl_shared_write_algo(&algo);
        return;
    }
    /* Deduplicate by DHT-specific seq so BH1750 updates or fast polls never feed duplicate timestamps to Kalman. */
    if (snap.dht_seq == 0u || snap.dht_seq == g_last_algo_dht_seq) return;
    g_last_algo_dht_seq = snap.dht_seq;

    memset(&algo, 0, sizeof(algo));
    algo.seq = snap.dht_seq;
    algo.ts_ms = snap.dht_ts_ms;
#ifdef THERMO_OWL_OPENHARMONY
    OwlKalmanStepResult kres;
    memset(&kres, 0, sizeof(kres));
    if (OwlKalmanTempUpdate(&g_kalman, snap.dht_ts_ms, (double)snap.temp_mc / 1000.0, 0, &kres) == 0) {
        algo.filtered_temp_mc = (int32_t)(kres.est_temp_c * 1000.0);
        algo.trend_mc_per_s = (int32_t)(kres.est_vel_c_s * 1000.0);
        algo.anomaly = kres.suspect;
        algo.valid = 1u;
    } else {
        algo.filtered_temp_mc = snap.temp_mc;
        algo.valid = 1u;
    }
#else
    algo.filtered_temp_mc = snap.temp_mc;
    algo.trend_mc_per_s = 0;
    algo.anomaly = 0u;
    algo.valid = 1u;
#endif
    (void)owl_shared_write_algo(&algo);
}

static void oled_task_entry(void *arg)
{
    (void)arg;
#ifdef THERMO_OWL_OPENHARMONY
    if (!g_hw_ready) return;
    if (++g_oled_ticks < 10u) return;
    g_oled_ticks = 0u;

    owl_sensor_snapshot_t snap;
    memset(&snap, 0, sizeof(snap));
    (void)owl_shared_read_sensor(&snap);

    OwlTemperatureSample hs;
    hs.seconds = g_oled_seconds;
    if ((snap.valid & OWL_SENSOR_VALID_DHT) != 0u) {
        hs.centi_celsius = (int16_t)(snap.temp_mc / 10);
        hs.valid = 1u;
    } else {
        hs.centi_celsius = 0;
        hs.valid = 0u;
    }
    OwlHistoryPush(&g_history, hs);

    if (!g_oled_ready) {
        g_oled_ready = (StartOledDisplay() == 0);
    }
    if (g_oled_ready && owl_shared_bus_lock(50u) == OWL_OK) {
        OwlRenderSimulatedCurve(g_frame, &g_history, g_oled_seconds);
        if (OwlSsd1309Refresh(&g_display, g_frame) != 0) {
            g_oled_ready = 0;
        }
        (void)owl_shared_bus_unlock();
    }
    g_oled_seconds += OWL_SAMPLE_SECONDS;
#endif
}

static void idle_task_entry(void *arg)
{
    (void)arg;
}

#ifdef THERMO_OWL_ENABLE_NET
static void network_task_entry(void *arg)
{
    /* Networking runs in dedicated OwlNetTask (4KB stack) so SoftAP/TCP never block ADS. */
    (void)arg;
}
#else
static void network_task_entry(void *arg)
{
    (void)arg;
}
#endif

static void monitor_task_entry(void *arg)
{
    uint32_t start_ms = osal_time_now_ms();
    uint32_t inst = ++g_monitor_inst;
    ads_bridge_diag_t diag;
    load_stats_t cur_st;
    load_stats_t prev_st;
    uint8_t has_prev = 0u;
    owl_algo_snapshot_t algo;
    owl_sensor_snapshot_t snap;
    (void)arg;
    memset(&algo, 0, sizeof(algo));
    memset(&snap, 0, sizeof(snap));
    if (ads_bridge_get_diag(&g_bridge, &diag) == OWL_OK &&
        ads_bridge_get_stats(&g_bridge, &cur_st) == OWL_OK) {
        (void)ads_bridge_get_last_window(&g_bridge, &prev_st, &has_prev);
        (void)owl_shared_read_algo(&algo);
        (void)owl_shared_read_sensor(&snap);
        const char *reason = (cur_st.miss_jobs > 0u) ? "deadline_miss"
                           : (cur_st.overrun_jobs > 0u) ? "overrun"
                           : "ok";
        record_os_trace("monitor", inst, start_ms, start_ms, osal_time_now_ms(),
                        start_ms + 1000u, 10u, reason);
        osal_log(OWL_LOG_INFO, "sched",
                 "win=%lu adm=%lu rej=%lu cb=%lu cmp=%lu miss=%lu ovr=%lu "
                 "p_miss=%lu p_ovr=%lu c_miss=%lu c_ovr=%lu cfg_util_pm=%lu "
                 "temp_mc=%ld rh_pm=%lu lux=%lu valid=0x%x",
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
                 (long)algo.filtered_temp_mc,
                 (unsigned long)snap.rh_permil,
                 (unsigned long)snap.lux,
                 (unsigned int)snap.valid);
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

#ifdef THERMO_OWL_OPENHARMONY
    hw_init_bearpi();
#endif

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
    (void)task_config_set_entry(TASK_ID_OLED, oled_task_entry, NULL);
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

#ifdef THERMO_OWL_ENABLE_NET
    if (owl_hi3861_net_stop_thread() != 0) {
        /* Network thread did not confirm exit; retain shared locks/state. */
        return OWL_ERR_TIMEOUT;
    }
#endif
    if (g_compact_running) {
        g_compact_stop_req = 1;
        for (int i = 0; i < 50 && g_compact_running; ++i) {
            osal_sleep_ms(10u);
        }
        if (g_compact_running) return OWL_ERR_TIMEOUT;
    }

    if (!g_bringup_running) {
        owl_shared_state_deinit();
        g_last_algo_dht_seq = 0u;
        return OWL_OK;
    }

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
static void owl_compact_loop_entry(void *arg)
{
    uint32_t tick = 0u;
    (void)arg;
    printf("[Thermo_Owl] OwlCompactLoop fallback started (non-ADS cooperative mode)\n");
    while (!g_compact_stop_req) {
        uint32_t start_ms = osal_time_now_ms();
        sensor_task_entry(NULL);
        if ((tick % 2u) == 0u) {
            algorithm_task_entry(NULL);
            oled_task_entry(NULL);
        }
        if ((tick % 10u) == 0u) {
            owl_sensor_snapshot_t snap;
            owl_algo_snapshot_t algo;
            memset(&snap, 0, sizeof(snap));
            memset(&algo, 0, sizeof(algo));
            (void)owl_shared_read_sensor(&snap);
            (void)owl_shared_read_algo(&algo);
            uint32_t end_ms = osal_time_now_ms();
            record_os_trace("compact_monitor", ++g_monitor_inst, start_ms, start_ms, end_ms,
                            start_ms + 1000u, 10u, "compact_mode");
            osal_log(OWL_LOG_INFO, "compact",
                     "temp_mc=%ld filt_mc=%ld rh_pm=%lu lux=%lu valid=0x%x",
                     (long)snap.temp_mc, (long)algo.filtered_temp_mc,
                     (unsigned long)snap.rh_permil, (unsigned long)snap.lux,
                     (unsigned int)snap.valid);
        }
        tick++;
        uint32_t elapsed = osal_time_now_ms() - start_ms;
        if (elapsed < 100u) {
            uint32_t d = ((100u - elapsed) * g_tick_hz + 999u) / 1000u;
            (void)osDelay(d ? d : 1u);
        } else {
            (void)osDelay(1u);
        }
    }
    g_compact_running = 0;
}

static void ThermoOwlSchedBringup(void)
{
    int data_ready = 0;
    int rc = thermo_owl_sched_bringup_start();
    if (rc == OWL_OK) {
        data_ready = 1;
    } else if (!g_bringup_running) {
        /* Only enter compact fallback when start() confirmed all partial tasks exited. */
        printf("[Thermo_Owl] nine-thread ADS bringup failed (rc=%d), starting compact fallback\n", rc);
        if (osal_init() == OWL_OK && owl_shared_state_init() == OWL_OK) {
            hw_init_bearpi();
            osThreadAttr_t attr;
            memset(&attr, 0, sizeof(attr));
            attr.name = "OwlCompactLoop";
            attr.stack_size = 4096u;
            attr.priority = osPriorityNormal;
            g_compact_stop_req = 0;
            g_compact_running = 1;
            if (osThreadNew(owl_compact_loop_entry, NULL, &attr) != NULL) {
                data_ready = 1;
            } else {
                g_compact_running = 0;
                printf("[Thermo_Owl] OwlCompactLoop create failed\n");
            }
        }
    } else {
        printf("[Thermo_Owl] nine-thread ADS partial stop failed; refusing concurrent fallback\n");
    }
#ifdef THERMO_OWL_ENABLE_NET
    if (data_ready) {
        owl_hi3861_net_start_thread();
    } else {
        printf("[Thermo_Owl][NET] skipped starting OwlNetTask because shared state is not ready\n");
    }
#endif
}

APP_FEATURE_INIT(ThermoOwlSchedBringup);
#endif

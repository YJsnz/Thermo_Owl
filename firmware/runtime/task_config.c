/**
 * @file    task_config.c
 * @brief   九个系统任务的统一静态配置表与注册管理（仅依赖 OSAL / task_manager）。
 *
 * 任务 ID 与编号（全项目唯一一套）：
 *   1 SensorTask   2 AlgorithmTask  3 GimbalTask    4 OLEDTask    5 TFTTask
 *   6 InputTask    7 NetworkTask    8 SchedulerTask 9 MonitorTask
 *
 * 占位入口说明：
 *   本批仅实现 Runtime 配置/依赖/启停编排，不实现业务功能。
 *   task_config_stub_entry 为占位入口，不得视为业务逻辑已实现；
 *   真实业务在后续阶段按接口接入并替换 entry。
 */
#include "task_config.h"
#include "task_manager.h"
#include "osal.h"

#define TASK_CONFIG_STACK_BUDGET (24u * 1024u)
/* 与下方配置表逐项一致的栈合计（编译期预算校验，测试另逐项核对） */
#define TASK_CONFIG_STACK_SUM \
    (2048u + 3072u + 2048u + 2048u + 2560u + 1536u + 3072u + 2048u + 2048u)

_Static_assert(TASK_ID_COUNT == 9, "nine system tasks expected");
_Static_assert(TASK_CONFIG_STACK_SUM <= TASK_CONFIG_STACK_BUDGET,
               "nine-task stack sum exceeds 24 KB budget");

/* 占位入口：不做任何业务计算，仅用于验证 Runtime 的线程/调度链路 */
static void task_config_stub_entry(void *arg)
{
    (void)arg;
}

static const task_desc_t g_config[TASK_ID_COUNT + 1] = {
    [TASK_ID_SENSOR] = {
        "SensorTask", task_config_stub_entry, NULL, 24, 2048u, 100u, 100u, CRIT_HIGH
    },
    [TASK_ID_ALGORITHM] = {
        "AlgorithmTask", task_config_stub_entry, NULL, 26, 3072u, 200u, 200u, CRIT_HIGH
    },
    [TASK_ID_GIMBAL] = {
        "GimbalTask", task_config_stub_entry, NULL, 22, 2048u, 100u, 100u, CRIT_MID
    },
    [TASK_ID_OLED] = {
        "OLEDTask", task_config_stub_entry, NULL, 18, 2048u, 200u, 200u, CRIT_MID
    },
    [TASK_ID_TFT] = {
        "TFTTask", task_config_stub_entry, NULL, 14, 2560u, 500u, 500u, CRIT_LOW
    },
    [TASK_ID_INPUT] = {
        "InputTask", task_config_stub_entry, NULL, 20, 1536u, 100u, 100u, CRIT_MID
    },
    [TASK_ID_NETWORK] = {
        "NetworkTask", task_config_stub_entry, NULL, 16, 3072u, 1000u, 1000u, CRIT_MID
    },
    [TASK_ID_SCHEDULER] = {
        "SchedulerTask", task_config_stub_entry, NULL, 30, 2048u, 50u, 50u, CRIT_HIGH
    },
    [TASK_ID_MONITOR] = {
        "MonitorTask", task_config_stub_entry, NULL, 8, 2048u, 1000u, 1000u, CRIT_LOW
    }
};

/* 可覆盖的任务入口表（默认 NULL 表示使用 g_config 的占位入口） */
static task_entry_t g_entry_override[TASK_ID_COUNT + 1];
static void        *g_arg_override[TASK_ID_COUNT + 1];

/* 配置任务在任务管理器中的实际 ID（0 表示当前不由本模块持有） */
static uint16_t g_mgr_ids[TASK_ID_COUNT + 1];

static int id_valid(task_id_t id)
{
    int v = (int)id;
    return (v >= (int)TASK_ID_SENSOR && v <= (int)TASK_ID_MONITOR);
}

int task_config_set_entry(task_id_t id, task_entry_t entry, void *arg)
{
    if (!id_valid(id) || entry == NULL) return OWL_ERR_PARAM;
    g_entry_override[id] = entry;
    g_arg_override[id] = arg;
    return OWL_OK;
}

void task_config_reset_entries(void)
{
    int i;
    for (i = 0; i <= TASK_ID_COUNT; i++) {
        g_entry_override[i] = NULL;
        g_arg_override[i] = NULL;
    }
}

int task_config_count(void)
{
    return TASK_ID_COUNT;
}

const task_desc_t *task_config_get(task_id_t id)
{
    if (!id_valid(id)) return NULL;
    return &g_config[id];
}

const char *task_config_name(task_id_t id)
{
    if (!id_valid(id)) return NULL;
    return g_config[id].name;
}

int task_config_register_all(void)
{
    int registered[TASK_ID_COUNT];
    int count = 0;
    int i, j, rc;

    if (task_count() < 0) return OWL_ERR_STATE; /* 任务管理器未初始化 */

    for (i = 1; i <= TASK_ID_COUNT; i++) {
        task_desc_t d = g_config[i];
        if (g_entry_override[i] != NULL) {
            d.entry = g_entry_override[i];
            d.arg   = g_arg_override[i];
        }
        rc = task_register(&d);
        if (rc < 0) {
            osal_log(OWL_LOG_ERROR, "task_config", "register %s failed: %d", d.name, rc);
            /* 原子回滚：只注销本次已注册项 */
            for (j = count - 1; j >= 0; j--) {
                int rid = registered[j];
                (void)task_unregister(task_config_name((task_id_t)rid));
                g_mgr_ids[rid] = 0;
            }
            return rc;
        }
        registered[count++] = i;
        g_mgr_ids[i] = (uint16_t)rc;
    }
    return count;
}

int task_config_unregister_all(void)
{
    int i, ok = 0;

    for (i = 1; i <= TASK_ID_COUNT; i++) {
        const char *name = task_config_name((task_id_t)i);
        int rc;

        if (g_mgr_ids[i] == 0) continue;
        rc = task_unregister(name);
        if (rc == OWL_OK) {
            ok++;
            g_mgr_ids[i] = 0;
        } else if (rc == OWL_ERR_PARAM) {
            /* 任务已被外部注销：清理本地记录 */
            g_mgr_ids[i] = 0;
        } else {
            osal_log(OWL_LOG_ERROR, "task_config", "unregister %s failed: %d", name, rc);
        }
    }
    return ok;
}

int task_config_manager_id(task_id_t id)
{
    task_state_t st;

    if (!id_valid(id)) return OWL_ERR_PARAM;
    if (g_mgr_ids[id] == 0) return OWL_ERR_STATE;
    /* 校验任务当前是否仍存在于任务管理器，防止外部注销后返回过期映射 */
    if (task_get_state(task_config_name(id), &st) != OWL_OK) {
        g_mgr_ids[id] = 0;
        return OWL_ERR_STATE;
    }
    return (int)g_mgr_ids[id];
}

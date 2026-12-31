/**
 * @file    task_runtime.c
 * @brief   依赖关系管理与依赖感知启停编排实现（M1 第二批，平台无关）。
 *
 * 设计要点：
 *   - 依赖表为静态位图 g_dep_mask[task]（bit(dep-1) 表示 task 依赖 dep），无动态分配。
 *   - 依赖语义：A 依赖 B 表示 B 必须先成功启动，A 才能启动；仅用于生命周期顺序，
 *     不做数据等待/同步（无队列）。
 *   - 拓扑排序：Kahn 算法 + 每轮选择 ID 最小的可启动任务，结果确定。
 *   - 完整性检查与环检测都只针对已注册的配置任务，未注册任务不参与启停。
 *   - 任务状态严格使用 thermo_owl.h 中已有枚举，不新增状态。
 */
#include "task_runtime.h"
#include "task_config.h"
#include "task_manager.h"
#include "osal.h"

#include <string.h>

static uint16_t g_dep_mask[TASK_ID_COUNT + 1];
static int (*g_fault_hook)(task_id_t task, void *ctx) = NULL;
static void *g_fault_ctx = NULL;
static task_runtime_event_hook_t g_event_hook = NULL;
static void *g_event_ctx = NULL;

/* ---------------- 内部辅助 ---------------- */

static int id_valid(task_id_t id)
{
    int v = (int)id;
    return (v >= (int)TASK_ID_SENSOR && v <= (int)TASK_ID_MONITOR);
}

/* 现有状态中视为“已启动/活跃”的状态集合；M1 实际使用 READY/RUNNING */
static int is_active_state(task_state_t st)
{
    return st == TASK_STATE_READY || st == TASK_STATE_RUNNING ||
           st == TASK_STATE_BLOCKED || st == TASK_STATE_SUSPENDED;
}

static void emit_event(task_runtime_event_t evt, task_id_t id)
{
    if (g_event_hook) g_event_hook(evt, id, g_event_ctx);
}

static int config_task_registered(task_id_t id)
{
    task_state_t st;
    const char *name = task_config_name(id);

    if (!name) return 0;
    return task_get_state(name, &st) == OWL_OK;
}

/*
 * 计算已注册配置任务的拓扑顺序（依赖先于依赖方）。
 * 返回：
 *   OWL_OK        成功；*n_out 为已注册任务数量，*bad_task 为 0；
 *   OWL_ERR_STATE 任务管理器未初始化；
 *   OWL_ERR_DEP   某个已注册任务的依赖目标未注册；*bad_task 为依赖方任务 ID；
 *   OWL_ERR_CYCLE 依赖成环。
 */
static int compute_topo(task_id_t *order, int max, int *n_out, int *bad_task)
{
    int registered[TASK_ID_COUNT + 1];
    int done[TASK_ID_COUNT + 1];
    int indeg[TASK_ID_COUNT + 1];
    int i, j, n = 0, count = 0, step;

    if (bad_task) *bad_task = 0;
    if (n_out) *n_out = 0;

    if (task_count() < 0) return OWL_ERR_STATE;

    for (i = 1; i <= TASK_ID_COUNT; i++) {
        registered[i] = config_task_registered((task_id_t)i);
        done[i] = 0;
        indeg[i] = 0;
        if (registered[i]) count++;
    }

    /* 1) 完整性检查：已注册任务声明的每个依赖目标都必须已注册 */
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        if (!registered[i]) continue;
        for (j = 1; j <= TASK_ID_COUNT; j++) {
            if ((g_dep_mask[i] & (uint16_t)(1u << (j - 1))) && !registered[j]) {
                if (bad_task) *bad_task = i;
                return OWL_ERR_DEP;
            }
        }
    }

    /* 2) 计算入度（依赖数量） */
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        if (!registered[i]) continue;
        for (j = 1; j <= TASK_ID_COUNT; j++) {
            if (g_dep_mask[i] & (uint16_t)(1u << (j - 1))) indeg[i]++;
        }
    }

    /* 3) Kahn 拓扑排序：每轮选 ID 最小的零依赖任务，保证顺序确定 */
    for (step = 0; step < count; step++) {
        int pick = -1;
        for (i = 1; i <= TASK_ID_COUNT; i++) {
            if (registered[i] && !done[i] && indeg[i] == 0) {
                pick = i;
                break;
            }
        }
        if (pick < 0) return OWL_ERR_CYCLE;

        done[pick] = 1;
        if (order && n < max) order[n] = (task_id_t)pick;
        n++;

        for (i = 1; i <= TASK_ID_COUNT; i++) {
            if (registered[i] && !done[i] &&
                (g_dep_mask[i] & (uint16_t)(1u << (pick - 1)))) {
                indeg[i]--;
            }
        }
    }

    if (n_out) *n_out = n;
    return OWL_OK;
}

/* ---------------- 依赖表 ---------------- */

int task_runtime_deps_reset(void)
{
    memset(g_dep_mask, 0, sizeof(g_dep_mask));
    return OWL_OK;
}

int task_runtime_dep_add(task_id_t task, task_id_t depends_on)
{
    if (!id_valid(task) || !id_valid(depends_on)) return OWL_ERR_PARAM;
    if (task == depends_on) return OWL_ERR_PARAM; /* 自依赖非法 */
    g_dep_mask[task] |= (uint16_t)(1u << ((int)depends_on - 1));
    return OWL_OK;
}

/*
 * 九任务默认依赖表（依据项目总体设计 §4.1 数据流）：
 *   AlgorithmTask 依赖 SensorTask
 *   GimbalTask    依赖 AlgorithmTask（待业务接口确认的初步依赖）
 *   OLEDTask      依赖 AlgorithmTask
 *   TFTTask       依赖 AlgorithmTask
 *   NetworkTask   依赖 AlgorithmTask
 * InputTask / SchedulerTask / MonitorTask 在 M1 无数据依赖，不人为添加。
 */
int task_runtime_deps_load_default(void)
{
    int rc;

    (void)task_runtime_deps_reset();
    rc = task_runtime_dep_add(TASK_ID_ALGORITHM, TASK_ID_SENSOR);
    if (rc == OWL_OK) rc = task_runtime_dep_add(TASK_ID_GIMBAL, TASK_ID_ALGORITHM);
    if (rc == OWL_OK) rc = task_runtime_dep_add(TASK_ID_OLED, TASK_ID_ALGORITHM);
    if (rc == OWL_OK) rc = task_runtime_dep_add(TASK_ID_TFT, TASK_ID_ALGORITHM);
    if (rc == OWL_OK) rc = task_runtime_dep_add(TASK_ID_NETWORK, TASK_ID_ALGORITHM);
    return rc;
}

int task_runtime_deps_validate(void)
{
    int n = 0, bad = 0;
    return compute_topo(NULL, 0, &n, &bad);
}

int task_runtime_dep_check(task_id_t task)
{
    int j;

    if (!id_valid(task)) return OWL_ERR_PARAM;
    if (task_count() < 0) return OWL_ERR_STATE;
    if (!config_task_registered(task)) return OWL_ERR_PARAM;

    for (j = 1; j <= TASK_ID_COUNT; j++) {
        task_state_t st;
        const char *dep_name;

        if (!(g_dep_mask[task] & (uint16_t)(1u << (j - 1)))) continue;
        dep_name = task_config_name((task_id_t)j);
        if (!dep_name) return OWL_ERR_DEP;
        if (task_get_state(dep_name, &st) != OWL_OK) return OWL_ERR_DEP;
        if (!is_active_state(st)) return OWL_ERR_DEP; /* 依赖必须先成功启动 */
    }
    return OWL_OK;
}

int task_runtime_topo_order(task_id_t *order, int max)
{
    task_id_t tmp[TASK_ID_COUNT];
    int n = 0, bad = 0, rc;

    if (!order || max < 0) return OWL_ERR_PARAM;
    rc = compute_topo(tmp, TASK_ID_COUNT, &n, &bad);
    if (rc != OWL_OK) return rc;
    if (n > max) return OWL_ERR_PARAM; /* 输出缓冲区不足 */
    if (n > 0) memcpy(order, tmp, (size_t)n * sizeof(task_id_t));
    return n;
}

/* ---------------- 启动 / 停止编排 ---------------- */

int task_runtime_start_all(task_runtime_start_result_t *out)
{
    task_runtime_start_result_t res;
    task_id_t order[TASK_ID_COUNT];
    task_id_t launched[TASK_ID_COUNT];
    int n = 0, bad = 0, rc = OWL_OK, i, launched_n = 0;

    res.started = 0;
    res.failed_id = 0;
    res.error = OWL_OK;
    res.rolled_back = 0;

    if (task_count() < 0) {
        res.error = OWL_ERR_STATE;
        if (out) *out = res;
        return OWL_ERR_STATE;
    }

    rc = compute_topo(order, TASK_ID_COUNT, &n, &bad);
    if (rc != OWL_OK) {
        res.error = rc;
        res.failed_id = (rc == OWL_ERR_DEP) ? bad : 0;
        if (out) *out = res;
        osal_log(OWL_LOG_ERROR, "task_runtime", "start_all dependency check failed: %d (task %d)",
                 rc, res.failed_id);
        return rc;
    }

    for (i = 0; i < n; i++) {
        task_id_t id = order[i];
        const char *name = task_config_name(id);
        task_state_t st;

        if (!name || task_get_state(name, &st) != OWL_OK) {
            res.failed_id = (int)id;
            res.error = OWL_ERR_STATE;
            rc = OWL_ERR_STATE;
            goto rollback;
        }

        if (is_active_state(st)) {
            /* 原本已在运行：跳过，不属于本次启动，不参与回滚 */
            continue;
        }
        if (st == TASK_STATE_STOPPING) {
            res.failed_id = (int)id;
            res.error = OWL_ERR_STATE;
            rc = OWL_ERR_STATE;
            goto rollback;
        }

        emit_event(TASK_RUNTIME_EVT_START_BEGIN, id);

        /* 启动前依赖检查：依赖必须已处于活跃状态（本次或之前已成功启动） */
        rc = task_runtime_dep_check(id);
        if (rc != OWL_OK) {
            emit_event(TASK_RUNTIME_EVT_START_FAIL, id);
            res.failed_id = (int)id;
            res.error = rc;
            goto rollback;
        }

        if (g_fault_hook) {
            int frc = g_fault_hook(id, g_fault_ctx);
            if (frc != OWL_OK) {
                emit_event(TASK_RUNTIME_EVT_START_FAIL, id);
                res.failed_id = (int)id;
                res.error = frc;
                rc = frc;
                goto rollback;
            }
        }

        rc = task_start(name);
        if (rc != OWL_OK) {
            emit_event(TASK_RUNTIME_EVT_START_FAIL, id);
            res.failed_id = (int)id;
            res.error = rc;
            goto rollback;
        }

        emit_event(TASK_RUNTIME_EVT_START_OK, id);
        launched[launched_n++] = id;
        res.started++;
    }

    if (out) *out = res;
    return OWL_OK;

rollback:
    /* 仅按本次启动顺序的逆序回滚本次启动的任务 */
    for (i = launched_n - 1; i >= 0; i--) {
        task_id_t rid = launched[i];
        const char *rname = task_config_name(rid);
        int src;

        emit_event(TASK_RUNTIME_EVT_ROLLBACK_BEGIN, rid);
        src = task_stop(rname);
        if (src == OWL_OK) {
            res.rolled_back++;
            emit_event(TASK_RUNTIME_EVT_ROLLBACK_OK, rid);
        } else {
            osal_log(OWL_LOG_ERROR, "task_runtime", "rollback stop %s failed: %d",
                     rname ? rname : "?", src);
        }
    }

    if (out) *out = res;
    osal_log(OWL_LOG_ERROR, "task_runtime", "start_all failed at task %d (error %d), rolled back %d",
             res.failed_id, res.error, res.rolled_back);
    return (res.error != OWL_OK) ? res.error : rc;
}

int task_runtime_stop_all(task_runtime_stop_result_t *out)
{
    task_runtime_stop_result_t res;
    task_id_t order[TASK_ID_COUNT];
    int n = 0, bad = 0, rc, i;
    int first_err = OWL_OK;
    int first_failed = 0;

    res.stopped = 0;
    res.failed_id = 0;
    res.error = OWL_OK;

    if (task_count() < 0) {
        res.error = OWL_ERR_STATE;
        if (out) *out = res;
        return OWL_ERR_STATE;
    }

    rc = compute_topo(order, TASK_ID_COUNT, &n, &bad);
    if (rc != OWL_OK) {
        res.error = rc;
        res.failed_id = (rc == OWL_ERR_DEP) ? bad : 0;
        if (out) *out = res;
        osal_log(OWL_LOG_ERROR, "task_runtime", "stop_all dependency check failed: %d (task %d)",
                 rc, res.failed_id);
        return rc;
    }

    /* 按拓扑逆序停止：被依赖者（数据生产者）后停止 */
    for (i = n - 1; i >= 0; i--) {
        task_id_t id = order[i];
        const char *name = task_config_name(id);
        task_state_t st;
        int src;

        if (!name || task_get_state(name, &st) != OWL_OK) continue;
        if (!is_active_state(st)) continue; /* 非活跃任务无需停止（含 STOPPING/ERROR/CREATED 等） */

        emit_event(TASK_RUNTIME_EVT_STOP_BEGIN, id);
        src = task_stop(name);
        if (src == OWL_OK) {
            res.stopped++;
            emit_event(TASK_RUNTIME_EVT_STOP_OK, id);
        } else {
            if (first_err == OWL_OK) {
                first_err = src;
                first_failed = (int)id;
            }
            osal_log(OWL_LOG_ERROR, "task_runtime", "stop_all stop %s failed: %d", name, src);
        }
    }

    res.error = first_err;
    res.failed_id = first_failed;
    if (out) *out = res;
    return first_err;
}

/* ---------------- 测试专用钩子 ---------------- */

void task_runtime_set_fault_hook(int (*hook)(task_id_t task, void *ctx), void *ctx)
{
    g_fault_hook = hook;
    g_fault_ctx = ctx;
}

void task_runtime_set_event_hook(task_runtime_event_hook_t hook, void *ctx)
{
    g_event_hook = hook;
    g_event_ctx = ctx;
}

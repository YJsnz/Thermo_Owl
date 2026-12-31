/**
 * @file    sched_exec.c
 * @brief   M2 第二批真实执行层实现：独立执行线程、释放调度、分片计量、窗口反馈。
 *
 * 说明：
 *   - 真实执行层不实现任何策略，只按 scheduler_ops_t 调用顺序驱动核心。
 *   - entry(arg) 整函数执行、不可中途抢占，真实路径永不产生 PREEMPT 事件。
 *   - 不调用 malloc/free；线程经 OSAL 创建，停止时由 osal_thread_join 回收，
 *     不调用 TerminateThread（不打断正在执行的 entry）。
 *   - 作业参数表由调用方传入（静态配置表），入口默认来自 task_config_get()。
 */
#include <string.h>
#include "sched_exec.h"
#include "task_config.h"
#include "osal.h"

#define SCHED_EXEC_CATCHUP_BATCH 1024u   /* 每轮每实例最多补齐的周期数（不跳周期） */
#define SCHED_EXEC_POLL_MAX_MS   10u     /* 空转轮询上限（毫秒） */
#define SCHED_EXEC_THREAD_NAME   "sched_exec"
#define SCHED_EXEC_THREAD_PRIO   30

/* 与调度核心 sched_common.c 的 §5.2 默认参数保持一致（params==NULL 时使用） */
static const ads_params_t k_default_params = {
    1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u
};

struct sched_exec {
    uint8_t in_use;
    uint8_t initialized;
    uint8_t running;
    volatile uint8_t stop_requested;
    uint8_t task_count;
    uint8_t reserved[3];
    sched_policy_t policy;
    scheduler_t *sched;
    const scheduler_ops_t *ops;
    ads_params_t cfg;
    uint32_t start_ms;
    uint32_t next_feedback_ms;
    ads_task_param_t params[SCHED_MAX_TASKS];
    uint16_t task_ids[SCHED_MAX_TASKS];
    uint32_t period_ms[SCHED_MAX_TASKS];
    uint32_t next_release[SCHED_MAX_TASKS];
    task_entry_t entries[SCHED_MAX_TASKS];
    void *args[SCHED_MAX_TASKS];
    size_t stack_bytes[SCHED_MAX_TASKS];
    osal_thread_t *thread;
    uint32_t diag_feedback_windows;
    uint32_t diag_release_calls;
    uint32_t diag_entry_runs;
    uint32_t diag_slice_records;
};

static struct sched_exec g_exec_pool[SCHED_EXEC_MAX_INSTANCES];

/* 无符号回绕安全的时间比较：now 是否已到达或超过 target */
static int time_reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

static int task_in_table(const sched_exec_cfg_t *cfg, uint16_t task_id)
{
    int i;
    for (i = 0; i < cfg->task_count; ++i)
        if (cfg->tasks[i].task_id == task_id) return 1;
    return 0;
}

static const sched_exec_entry_t *find_override(const sched_exec_cfg_t *cfg,
                                               uint16_t task_id)
{
    int i;
    if (cfg->entries == NULL) return NULL;
    for (i = 0; i < cfg->entry_count; ++i)
        if (cfg->entries[i].task_id == task_id) return &cfg->entries[i];
    return NULL;
}

/*
 * 解析每个任务的入口/arg/栈：优先覆盖表，否则取 task_config_get() 的生产描述。
 * 任何覆盖项非法（entry 为 NULL 或 task_id 不在任务集中）或生产入口缺失均返回错误。
 */
static int resolve_entries(const sched_exec_cfg_t *cfg, task_entry_t *entry,
                           void **arg, size_t *stack)
{
    int i;
    for (i = 0; i < cfg->entry_count; ++i) {
        if (cfg->entries[i].entry == NULL) return OWL_ERR_PARAM;
        if (!task_in_table(cfg, cfg->entries[i].task_id)) return OWL_ERR_PARAM;
    }
    for (i = 0; i < cfg->task_count; ++i) {
        uint16_t tid = cfg->tasks[i].task_id;
        const sched_exec_entry_t *ov = find_override(cfg, tid);
        if (ov != NULL) {
            entry[i] = ov->entry;
            arg[i] = ov->arg;
            stack[i] = (ov->stack_bytes == 0u)
                           ? (size_t)SCHED_EXEC_DEFAULT_STACK_BYTES : ov->stack_bytes;
        } else {
            const task_desc_t *d = task_config_get((task_id_t)tid);
            if (d == NULL || d->entry == NULL) return OWL_ERR_PARAM;
            entry[i] = d->entry;
            arg[i] = d->arg;
            stack[i] = (d->stack_bytes == 0u)
                           ? (size_t)SCHED_EXEC_DEFAULT_STACK_BYTES : d->stack_bytes;
        }
    }
    return OWL_OK;
}

static int find_task_index(const sched_exec_t *e, uint16_t task_id)
{
    int i;
    for (i = 0; i < (int)e->task_count; ++i)
        if (e->task_ids[i] == task_id) return i;
    return -1;
}

/* 逐周期补齐到期释放（不跳周期）；单轮有批次上限，未补完的在后续轮次继续 */
static void release_due(sched_exec_t *e, uint32_t now)
{
    uint32_t budget = SCHED_EXEC_CATCHUP_BATCH;
    int i;
    for (i = 0; i < (int)e->task_count && budget > 0u; ++i) {
        while (time_reached(now, e->next_release[i])) {
            e->ops->on_release(e->sched, e->task_ids[i], e->next_release[i]);
            e->diag_release_calls++;
            e->next_release[i] += e->period_ms[i];
            if (--budget == 0u) break;
        }
    }
}

/*
 * 从调度核心同步每个任务的有效周期（ADS 过载压缩或恢复后会更新 effective.period_ms）。
 */
static void sync_effective_periods(sched_exec_t *e)
{
    int i;
    for (i = 0; i < (int)e->task_count; ++i) {
        ads_task_param_t eff;
        if (scheduler_get_effective_param(e->sched, e->task_ids[i], &eff) == OWL_OK &&
            eff.period_ms > 0u) {
            e->period_ms[i] = eff.period_ms;
        }
    }
}

/*
 * 窗口边界：每窗口只调用一次 collect_stats + on_feedback。
 * 若 now 已跨过多个窗口，只采样一次并把边界推进到 now 之后的下一窗口。
 */
static void maybe_feedback(sched_exec_t *e, uint32_t now)
{
    load_stats_t stats;
    if (!time_reached(now, e->next_feedback_ms)) return;
    if (scheduler_collect_stats(e->sched, now, &stats) == OWL_OK) {
        e->ops->on_feedback(e->sched, &stats);
        sync_effective_periods(e);
    }
    e->diag_feedback_windows++;
    do {
        e->next_feedback_ms += e->cfg.feedback_window_ms;
    } while (time_reached(now, e->next_feedback_ms));
}

/* 计算到最近下一释放/反馈边界的有界等待（上限 SCHED_EXEC_POLL_MAX_MS） */
static uint32_t next_wake_delay(const sched_exec_t *e, uint32_t now)
{
    uint32_t earliest = e->next_feedback_ms;
    uint32_t delay;
    int i;
    for (i = 0; i < (int)e->task_count; ++i) {
        if (time_reached(now, e->next_release[i])) continue;
        if (!time_reached(earliest, e->next_release[i]))
            earliest = e->next_release[i];
    }
    if (time_reached(now, earliest)) return 0u;
    delay = earliest - now;
    return delay > SCHED_EXEC_POLL_MAX_MS ? SCHED_EXEC_POLL_MAX_MS : delay;
}

static void exec_thread_main(void *arg)
{
    sched_exec_t *e = (sched_exec_t *)arg;
    while (!e->stop_requested) {
        uint32_t now = osal_time_now_ms();
        uint32_t t0, t1, slice;
        int tid, idx;

        release_due(e, now);
        if (e->stop_requested) break;

        now = osal_time_now_ms();
        maybe_feedback(e, now);
        if (e->stop_requested) break;

        now = osal_time_now_ms();
        tid = e->ops->pick_next(e->sched, now);
        if (tid <= 0) {
            uint32_t delay = next_wake_delay(e, now);
            if (delay > 0u && !e->stop_requested) osal_sleep_ms(delay);
            continue;
        }
        idx = find_task_index(e, (uint16_t)tid);
        if (idx < 0) {
            osal_sleep_ms(1u);
            continue;
        }

        /* 整函数执行，不可中途抢占；exec_ms 为整函数墙钟耗时（至少 1 ms） */
        t0 = osal_time_now_ms();
        e->entries[idx](e->args[idx]);
        t1 = osal_time_now_ms();
        slice = t1 - t0;
        if (slice == 0u) slice = 1u;
        e->ops->on_slice_end(e->sched, (uint16_t)tid, slice, t1);
        e->diag_slice_records++;
        e->ops->on_job_complete(e->sched, (uint16_t)tid, t1);
        e->diag_entry_runs++;

        maybe_feedback(e, t1);
    }
}

sched_exec_t *sched_exec_create(void)
{
    uint32_t i;
    for (i = 0u; i < SCHED_EXEC_MAX_INSTANCES; ++i) {
        if (g_exec_pool[i].in_use == 0u) {
            memset(&g_exec_pool[i], 0, sizeof(g_exec_pool[i]));
            g_exec_pool[i].in_use = 1u;
            return &g_exec_pool[i];
        }
    }
    return NULL;
}

void sched_exec_destroy(sched_exec_t *e)
{
    if (e == NULL || e->in_use == 0u) return;
    if (e->initialized != 0u) {
        if (e->running != 0u || e->thread != NULL) return; /* 未停止，不释放 */
        (void)sched_exec_deinit(e);
    }
    memset(e, 0, sizeof(*e));
}

int sched_exec_init(sched_exec_t *e, const sched_exec_cfg_t *cfg)
{
    task_entry_t l_entries[SCHED_MAX_TASKS];
    void *l_args[SCHED_MAX_TASKS];
    size_t l_stacks[SCHED_MAX_TASKS];
    scheduler_t *sched;
    const scheduler_ops_t *ops;
    int rc, i;

    if (e == NULL || e->in_use == 0u) return OWL_ERR_PARAM;
    if (e->initialized != 0u) return OWL_ERR_STATE;
    if (cfg == NULL || cfg->tasks == NULL) return OWL_ERR_PARAM;
    if (cfg->task_count < 1 || cfg->task_count > (int)SCHED_MAX_TASKS)
        return OWL_ERR_PARAM;
    if ((int)cfg->policy < (int)SCHED_FIFO || (int)cfg->policy > (int)SCHED_ADS)
        return OWL_ERR_PARAM;
    if (cfg->entry_count < 0 ||
        (cfg->entry_count > 0 && cfg->entries == NULL))
        return OWL_ERR_PARAM;

    rc = resolve_entries(cfg, l_entries, l_args, l_stacks);
    if (rc != OWL_OK) return rc;

    sched = scheduler_create(cfg->policy);
    if (sched == NULL) return OWL_ERR_FULL; /* 策略已校验，失败只能是实例池满 */
    ops = scheduler_get_ops(sched);
    if (ops == NULL) {
        scheduler_destroy(sched);
        return OWL_ERR_STATE;
    }
    rc = ops->init(sched, cfg->tasks, cfg->task_count, cfg->params);
    if (rc != OWL_OK) {
        scheduler_destroy(sched);
        return rc;
    }
    rc = scheduler_set_event_sink(sched, cfg->sink, cfg->sink_user);
    if (rc != OWL_OK) {
        scheduler_destroy(sched);
        return rc;
    }

    e->policy = cfg->policy;
    e->sched = sched;
    e->ops = ops;
    e->cfg = (cfg->params != NULL) ? *cfg->params : k_default_params;
    e->task_count = (uint8_t)cfg->task_count;
    e->start_ms = cfg->start_ms;
    for (i = 0; i < cfg->task_count; ++i) {
        e->params[i] = cfg->tasks[i];
        e->task_ids[i] = cfg->tasks[i].task_id;
        e->period_ms[i] = cfg->tasks[i].period_ms;
        e->entries[i] = l_entries[i];
        e->args[i] = l_args[i];
        e->stack_bytes[i] = l_stacks[i];
    }
    e->thread = NULL;
    e->running = 0u;
    e->stop_requested = 0u;
    e->next_feedback_ms = 0u;
    e->diag_feedback_windows = 0u;
    e->diag_release_calls = 0u;
    e->diag_entry_runs = 0u;
    e->diag_slice_records = 0u;
    e->initialized = 1u;
    return OWL_OK;
}

int sched_exec_start(sched_exec_t *e)
{
    uint32_t base;
    size_t max_stack = SCHED_EXEC_DEFAULT_STACK_BYTES;
    int i, rc;

    if (e == NULL || e->in_use == 0u) return OWL_ERR_PARAM;
    if (e->initialized == 0u) return OWL_ERR_STATE;
    if (e->running != 0u || e->thread != NULL) return OWL_ERR_STATE;

    base = osal_time_now_ms();
    e->stop_requested = 0u;
    e->diag_feedback_windows = 0u;
    e->diag_release_calls = 0u;
    e->diag_entry_runs = 0u;
    e->diag_slice_records = 0u;
    for (i = 0; i < (int)e->task_count; ++i) {
        e->next_release[i] = base + e->start_ms;
        if (e->stack_bytes[i] > max_stack) max_stack = e->stack_bytes[i];
    }
    e->next_feedback_ms = base + e->cfg.feedback_window_ms;

    e->thread = osal_thread_create(SCHED_EXEC_THREAD_NAME, exec_thread_main, e,
                                   max_stack, SCHED_EXEC_THREAD_PRIO);
    if (e->thread == NULL) return OWL_ERR_NOMEM;
    rc = osal_thread_start(e->thread);
    if (rc != OWL_OK) {
        /* 线程仍处挂起且未执行任何入口，仅回收句柄（不涉及打断任务） */
        (void)osal_thread_stop(e->thread);
        e->thread = NULL;
        return rc;
    }
    e->running = 1u;
    return OWL_OK;
}

int sched_exec_stop(sched_exec_t *e, uint32_t timeout_ms)
{
    int rc;

    if (e == NULL || e->in_use == 0u) return OWL_ERR_PARAM;
    if (e->initialized == 0u) return OWL_ERR_STATE;
    if (e->running == 0u || e->thread == NULL) return OWL_ERR_STATE;

    e->stop_requested = 1u;
    rc = osal_thread_join(e->thread, timeout_ms);
    if (rc == OWL_OK) {
        e->thread = NULL;
        e->running = 0u;
        return OWL_OK;
    }
    if (rc == OWL_ERR_TIMEOUT) return OWL_ERR_TIMEOUT;
    return OWL_ERR_STATE;
}

int sched_exec_deinit(sched_exec_t *e)
{
    if (e == NULL || e->in_use == 0u) return OWL_ERR_PARAM;
    if (e->initialized == 0u) return OWL_ERR_STATE;
    if (e->running != 0u || e->thread != NULL) return OWL_ERR_STATE;

    if (e->ops != NULL && e->sched != NULL) e->ops->deinit(e->sched);
    if (e->sched != NULL) scheduler_destroy(e->sched);
    e->sched = NULL;
    e->ops = NULL;
    e->initialized = 0u;
    e->task_count = 0u;
    return OWL_OK;
}

int sched_exec_is_running(const sched_exec_t *e)
{
    if (e == NULL || e->in_use == 0u) return 0;
    return (e->running != 0u && e->thread != NULL) ? 1 : 0;
}

int sched_exec_get_diag(const sched_exec_t *e, sched_exec_diag_t *out)
{
    if (e == NULL || e->in_use == 0u || out == NULL) return OWL_ERR_PARAM;
    if (e->initialized == 0u) return OWL_ERR_STATE;
    if (e->running != 0u || e->thread != NULL) return OWL_ERR_STATE;
    out->feedback_windows = e->diag_feedback_windows;
    out->release_calls = e->diag_release_calls;
    out->entry_runs = e->diag_entry_runs;
    out->slice_records = e->diag_slice_records;
    return OWL_OK;
}

int sched_exec_collect_stats(sched_exec_t *e, uint32_t now_ms, load_stats_t *out)
{
    if (e == NULL || e->in_use == 0u || out == NULL) return OWL_ERR_PARAM;
    if (e->initialized == 0u) return OWL_ERR_STATE;
    if (e->running != 0u || e->thread != NULL) return OWL_ERR_STATE;
    return scheduler_collect_stats(e->sched, now_ms, out);
}

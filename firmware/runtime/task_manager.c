/**
 * @file    task_manager.c
 * @brief   Runtime 任务管理器实现（仅依赖 OSAL，平台无关）。
 *
 * 设计要点：
 *   - 任务表为静态数组（MAX_TASKS），无动态分配，注销即清槽位，避免内存泄漏（适配 Hi3861）。
 *   - 统一 trampoline 管理任务状态、周期循环与退出；停止采用“请求 + 等待自然退出”，不强制杀线程。
 *   - 通过 task_sched_ops_t 预留外部调度器接管的接口，与 ADS 不强耦合。
 */
#include "task_manager.h"
#include "osal.h"

#include <string.h>

#define TASK_MIN_STACK 1024u
#define TASK_MAX_STACK (64u * 1024u)
#define TASK_STOP_SLICE_MS 50u    /* 停止响应分片：sleep 分段以便及时检查 stop_req */

typedef struct {
    int             used;
    uint16_t        id;
    task_desc_t     desc;
    task_state_t    state;
    osal_thread_t  *thread;
    volatile int    stop_req;      /* 停止请求标志 */
    uint32_t        start_time_ms;
    uint32_t        run_count;
    uint32_t        last_exec_ms;
    uint32_t        total_exec_ms;
    int             last_error;
} tcb_t;

static tcb_t        g_tasks[MAX_TASKS];
static int          g_inited = 0;
static osal_mutex_t *g_lock  = NULL;
static const task_sched_ops_t *g_sched = NULL;  /* 约定在任务启动前设置 */
static uint16_t     g_next_id = 1;

/* ---------------- 内部辅助（*_locked 表示调用者已持有 g_lock） ---------------- */

static tcb_t *find_by_name_locked(const char *name)
{
    int i;
    if (!name) return NULL;
    for (i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].used &&
            strncmp(g_tasks[i].desc.name, name, MAX_NAME) == 0) {
            return &g_tasks[i];
        }
    }
    return NULL;
}

static void set_state(tcb_t *t, task_state_t st)
{
    if (!g_lock) { t->state = st; return; }
    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    t->state = st;
    (void)osal_mutex_unlock(g_lock);
}

static int validate_desc(const task_desc_t *d)
{
    size_t len = 0;
    if (!d) return OWL_ERR_PARAM;
    if (!d->entry) return OWL_ERR_PARAM;
    while (len < MAX_NAME && d->name[len] != '\0') len++;
    if (len == 0 || len >= MAX_NAME) return OWL_ERR_PARAM;
    if (d->priority < 0 || d->priority > 31) return OWL_ERR_PARAM;
    if (d->stack_bytes < TASK_MIN_STACK || d->stack_bytes > TASK_MAX_STACK) return OWL_ERR_PARAM;
    if ((d->stack_bytes % 256u) != 0) return OWL_ERR_PARAM;
    if (d->period_ms > 0) {
        if (d->deadline_ms == 0 || d->deadline_ms > d->period_ms) return OWL_ERR_PARAM;
    } else {
        if (d->deadline_ms != 0) return OWL_ERR_PARAM; /* 一次性任务截止须为 0 */
    }
    if (d->criticality < CRIT_LOW || d->criticality > CRIT_HIGH) return OWL_ERR_PARAM;
    return OWL_OK;
}

/* ---------------- 统一线程入口（trampoline） ---------------- */

static void task_trampoline(void *arg)
{
    tcb_t *t = (tcb_t *)arg;

    set_state(t, TASK_STATE_RUNNING);
    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    t->start_time_ms = osal_time_now_ms();
    (void)osal_mutex_unlock(g_lock);

    if (t->desc.period_ms == 0) {
        /*
         * 一次性任务：执行一次。
         * 终态与统计更新放在同一临界区内一次写入，避免被后续逻辑覆盖：
         *   - 未被请求停止 -> DONE（自然完成）；
         *   - 执行期间收到停止请求 -> STOPPED。
         * 写入后立即返回，不再进入函数末尾的“周期任务停止”路径。
         */
        uint32_t t0 = osal_time_now_ms();
        if (t->desc.entry) t->desc.entry(t->desc.arg);
        uint32_t used = osal_time_now_ms() - t0;
        (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
        t->last_exec_ms = used;
        t->total_exec_ms += used;
        t->run_count++;
        t->state = t->stop_req ? TASK_STATE_STOPPED : TASK_STATE_DONE;
        (void)osal_mutex_unlock(g_lock);
        return;
    }

    /* 周期任务：按绝对时间基准推进，分片睡眠以响应停止请求 */
    {
        uint32_t next = osal_time_now_ms();
        while (!t->stop_req) {
            int admit = 1;
            const task_sched_ops_t *ops = g_sched;

            if (ops && ops->on_task_ready) {
                admit = (ops->on_task_ready(t->id, ops->ctx) == OWL_OK);
            }
            if (admit) {
                uint32_t t0 = osal_time_now_ms();
                if (t->desc.entry) t->desc.entry(t->desc.arg);
                uint32_t used = osal_time_now_ms() - t0;
                (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
                t->last_exec_ms = used;
                t->total_exec_ms += used;
                t->run_count++;
                (void)osal_mutex_unlock(g_lock);
                if (ops && ops->on_task_done) ops->on_task_done(t->id, used, ops->ctx);
            }
            {
                uint32_t period = t->desc.period_ms;
                if (ops && ops->get_period_ms) {
                    uint32_t eff_p = ops->get_period_ms(t->id, ops->ctx);
                    if (eff_p > 0u) period = eff_p;
                }
                next += period;
            }
            for (;;) {
                int32_t wait = (int32_t)(next - osal_time_now_ms());
                if (wait <= 0 || t->stop_req) break;
                osal_sleep_ms((uint32_t)(wait > (int32_t)TASK_STOP_SLICE_MS
                                             ? TASK_STOP_SLICE_MS : (uint32_t)wait));
            }
            if ((int32_t)(next - osal_time_now_ms()) <= 0) {
                next = osal_time_now_ms();  /* 落后则重置基准，避免漂移累积 */
            }
        }
    }

    /* 周期任务只有在收到停止请求后才会退出循环，终态为 STOPPED */
    set_state(t, TASK_STATE_STOPPED);
}

/* ---------------- 生命周期 ---------------- */

int task_manager_init(void)
{
    if (g_inited) return OWL_OK;
    g_lock = osal_mutex_create();
    if (!g_lock) return OWL_ERR_NOMEM;
    memset(g_tasks, 0, sizeof(g_tasks));
    g_sched   = NULL;
    g_next_id = 1;
    g_inited  = 1;
    return OWL_OK;
}

int task_manager_deinit(void)
{
    int i;
    if (!g_inited) return OWL_OK;

    (void)task_stop_all();

    /* 回收可能残留的线程句柄（如一次性任务 DONE 后未 join） */
    for (i = 0; i < MAX_TASKS; i++) {
        osal_thread_t *th = NULL;
        (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
        if (g_tasks[i].used && g_tasks[i].thread) {
            th = g_tasks[i].thread;
            g_tasks[i].thread = NULL;
        }
        (void)osal_mutex_unlock(g_lock);
        if (th) (void)osal_thread_join(th, 1000);
    }

    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    memset(g_tasks, 0, sizeof(g_tasks));
    g_sched   = NULL;
    g_next_id = 1;
    (void)osal_mutex_unlock(g_lock);

    osal_mutex_destroy(g_lock);
    g_lock   = NULL;
    g_inited = 0;
    return OWL_OK;
}

/* ---------------- 注册 / 注销 ---------------- */

int task_register(const task_desc_t *desc)
{
    int i, rc, slot = -1;
    uint16_t id;

    if (!g_inited) return OWL_ERR_STATE;
    rc = validate_desc(desc);
    if (rc != OWL_OK) return rc;

    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    if (find_by_name_locked(desc->name)) {
        (void)osal_mutex_unlock(g_lock);
        return OWL_ERR_STATE;                 /* 名称重复 */
    }
    for (i = 0; i < MAX_TASKS; i++) {
        if (!g_tasks[i].used) { slot = i; break; }
    }
    if (slot < 0) {
        (void)osal_mutex_unlock(g_lock);
        return OWL_ERR_FULL;                  /* 任务数量达上限 */
    }
    id = g_next_id++;
    if (g_next_id == 0) g_next_id = 1;        /* 跳过 0 */
    {
        tcb_t *t = &g_tasks[slot];
        memset(t, 0, sizeof(*t));
        t->used   = 1;
        t->id     = id;
        t->desc   = *desc;
        t->state  = TASK_STATE_CREATED;
        t->thread = NULL;
    }
    (void)osal_mutex_unlock(g_lock);
    return (int)id;
}

int task_unregister(const char *name)
{
    tcb_t *t;
    osal_thread_t *th = NULL;
    task_state_t st;
    int i, rc;

    if (!g_inited) return OWL_ERR_STATE;
    if (!name) return OWL_ERR_PARAM;

    /* 1) 仍在运行/启动中：先安全停止（内部等待线程退出并置 STOPPED） */
    if (task_get_state(name, &st) != OWL_OK) return OWL_ERR_PARAM;
    if (st == TASK_STATE_RUNNING || st == TASK_STATE_READY) {
        rc = task_stop(name);
        if (rc != OWL_OK) return rc;         /* 停止未完成：保留任务，避免线程访问已清空 TCB */
    }

    /* 2) 其他线程正在停止该任务：有界等待其结束（10ms × 300 = 3s 上限） */
    for (i = 0; i < 300; i++) {
        if (task_get_state(name, &st) != OWL_OK) return OWL_ERR_PARAM;
        if (st != TASK_STATE_STOPPING) break;
        osal_sleep_ms(10);
    }
    if (st == TASK_STATE_STOPPING) return OWL_ERR_TIMEOUT;

    /* 3) 取出可能残留的线程句柄（DONE / ERROR），锁外 join 回收 */
    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    t = find_by_name_locked(name);
    if (!t) {
        (void)osal_mutex_unlock(g_lock);
        return OWL_ERR_PARAM;
    }
    th = t->thread;
    t->thread = NULL;
    (void)osal_mutex_unlock(g_lock);

    if (th) {
        rc = osal_thread_join(th, 2000);
        if (rc != OWL_OK) {
            /* 线程仍未退出：恢复句柄并保留任务，不释放槽位 */
            (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
            t = find_by_name_locked(name);
            if (t && !t->thread) t->thread = th;
            (void)osal_mutex_unlock(g_lock);
            return rc;
        }
    }

    /* 4) 线程已退出：清槽释放任务表项 */
    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    t = find_by_name_locked(name);
    if (t) memset(t, 0, sizeof(*t));
    (void)osal_mutex_unlock(g_lock);
    return OWL_OK;
}

/* ---------------- 启动 / 停止 ---------------- */

int task_start(const char *name)
{
    tcb_t *t;
    osal_thread_t *th;

    if (!g_inited) return OWL_ERR_STATE;

    for (;;) {
        (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
        t = find_by_name_locked(name);
        if (!t) {
            (void)osal_mutex_unlock(g_lock);
            return OWL_ERR_PARAM;
        }
        if (t->state == TASK_STATE_RUNNING || t->state == TASK_STATE_READY ||
            t->state == TASK_STATE_STOPPING) {
            (void)osal_mutex_unlock(g_lock);
            return OWL_ERR_STATE;             /* 已在运行/启动中 */
        }
        if (t->thread) {
            /* DONE / ERROR 等残留句柄：锁外 join 回收后再启动，避免句柄泄漏 */
            osal_thread_t *stale = t->thread;
            int jrc;
            t->thread = NULL;
            (void)osal_mutex_unlock(g_lock);
            jrc = osal_thread_join(stale, 1000);
            if (jrc != OWL_OK) {
                tcb_t *cur;
                (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
                cur = find_by_name_locked(name);
                if (cur && !cur->thread) cur->thread = stale; /* 线程仍存活：放回句柄 */
                if (cur) cur->state = TASK_STATE_ERROR;
                (void)osal_mutex_unlock(g_lock);
                return OWL_ERR_STATE;
            }
            continue;                         /* 重新检查状态后启动 */
        }

        t->stop_req      = 0;
        t->state         = TASK_STATE_READY;
        t->run_count     = 0;
        t->total_exec_ms = 0;
        t->last_exec_ms  = 0;
        t->last_error    = 0;
        th = osal_thread_create(t->desc.name, task_trampoline, t,
                                t->desc.stack_bytes, t->desc.priority);
        if (!th) {
            t->state      = TASK_STATE_ERROR;
            t->last_error = OWL_ERR_NOMEM;
            (void)osal_mutex_unlock(g_lock);
            return OWL_ERR_NOMEM;
        }
        t->thread = th;
        (void)osal_mutex_unlock(g_lock);

        if (osal_thread_start(th) != OWL_OK) {
            tcb_t *cur;
            (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
            cur = find_by_name_locked(name);
            if (cur && cur->thread == th) {
                cur->thread     = NULL;
                cur->state      = TASK_STATE_ERROR;
                cur->last_error = OWL_ERR_STATE;
            }
            (void)osal_mutex_unlock(g_lock);
            (void)osal_thread_stop(th);
            return OWL_ERR_STATE;
        }
        return OWL_OK;
    }
}

int task_start_all(void)
{
    int i, started = 0;
    if (!g_inited) return OWL_ERR_STATE;

    for (i = 0; i < MAX_TASKS; i++) {
        char nm[MAX_NAME];
        int used;
        task_state_t st;
        (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
        used = g_tasks[i].used;
        st   = g_tasks[i].state;
        memcpy(nm, g_tasks[i].desc.name, MAX_NAME);
        nm[MAX_NAME - 1] = '\0';
        (void)osal_mutex_unlock(g_lock);
        if (used && st == TASK_STATE_CREATED) {
            if (task_start(nm) == OWL_OK) started++;
        }
    }
    return started;
}

int task_stop(const char *name)
{
    tcb_t *t;
    osal_thread_t *th;
    task_state_t st;
    uint32_t timeout_ms;
    int rc;

    if (!g_inited) return OWL_ERR_STATE;

    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    t = find_by_name_locked(name);
    if (!t) {
        (void)osal_mutex_unlock(g_lock);
        return OWL_ERR_PARAM;
    }
    st = t->state;
    if (st == TASK_STATE_STOPPED) {
        (void)osal_mutex_unlock(g_lock);
        return OWL_OK;
    }
    if (st == TASK_STATE_DONE) {
        /* 一次性任务已自然完成：不存在停止请求语义，保持 DONE，仅回收残留句柄 */
        th = t->thread;
        t->thread = NULL;
        (void)osal_mutex_unlock(g_lock);
        if (th && osal_thread_join(th, 1000) != OWL_OK) {
            tcb_t *cur;
            (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
            cur = find_by_name_locked(name);
            if (cur && !cur->thread) cur->thread = th;
            (void)osal_mutex_unlock(g_lock);
            return OWL_ERR_STATE;
        }
        return OWL_OK;
    }
    if (st == TASK_STATE_CREATED) {
        t->state = TASK_STATE_STOPPED;        /* 未启动：无线程可停 */
        (void)osal_mutex_unlock(g_lock);
        return OWL_OK;
    }
    if (st == TASK_STATE_STOPPING) {
        (void)osal_mutex_unlock(g_lock);
        return OWL_ERR_STATE;                 /* 已在停止流程中 */
    }

    t->stop_req = 1;
    t->state    = TASK_STATE_STOPPING;
    th = t->thread;
    timeout_ms  = 2000u + (t->desc.period_ms ? t->desc.period_ms : 0u);
    (void)osal_mutex_unlock(g_lock);

    if (!th) {
        (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
        t->state = TASK_STATE_STOPPED;
        (void)osal_mutex_unlock(g_lock);
        return OWL_OK;
    }

    rc = osal_thread_join(th, timeout_ms);
    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    if (rc == OWL_OK) {
        t->thread     = NULL;
        t->state      = TASK_STATE_STOPPED;
    } else {
        t->state      = TASK_STATE_ERROR;     /* 保留 thread 句柄以便后续处理 */
        t->last_error = rc;
    }
    (void)osal_mutex_unlock(g_lock);
    return rc;
}

int task_stop_all(void)
{
    int i, stopped = 0;
    if (!g_inited) return OWL_ERR_STATE;

    for (i = 0; i < MAX_TASKS; i++) {
        char nm[MAX_NAME];
        int used, active;
        (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
        used = g_tasks[i].used;
        active = (g_tasks[i].state == TASK_STATE_RUNNING ||
                  g_tasks[i].state == TASK_STATE_READY ||
                  g_tasks[i].state == TASK_STATE_STOPPING);
        memcpy(nm, g_tasks[i].desc.name, MAX_NAME);
        nm[MAX_NAME - 1] = '\0';
        (void)osal_mutex_unlock(g_lock);
        if (used && active) {
            if (task_stop(nm) == OWL_OK) stopped++;
        }
    }
    return stopped;
}

/* ---------------- 查询 ---------------- */

int task_get_state(const char *name, task_state_t *state)
{
    tcb_t *t;
    if (!g_inited) return OWL_ERR_STATE;
    if (!state) return OWL_ERR_PARAM;
    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    t = find_by_name_locked(name);
    if (!t) {
        (void)osal_mutex_unlock(g_lock);
        return OWL_ERR_PARAM;
    }
    *state = t->state;
    (void)osal_mutex_unlock(g_lock);
    return OWL_OK;
}

int task_query_status(const char *name, task_status_t *status)
{
    tcb_t *t;
    if (!g_inited) return OWL_ERR_STATE;
    if (!status) return OWL_ERR_PARAM;
    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    t = find_by_name_locked(name);
    if (!t) {
        (void)osal_mutex_unlock(g_lock);
        return OWL_ERR_PARAM;
    }
    memset(status, 0, sizeof(*status));
    status->task_id       = t->id;
    memcpy(status->name, t->desc.name, MAX_NAME);
    status->name[MAX_NAME - 1] = '\0';
    status->state         = t->state;
    status->priority      = t->desc.priority;
    status->stack_bytes   = t->desc.stack_bytes;
    status->period_ms     = t->desc.period_ms;
    status->deadline_ms   = t->desc.deadline_ms;
    status->start_time_ms = t->start_time_ms;
    status->run_count     = t->run_count;
    status->last_exec_ms  = t->last_exec_ms;
    status->avg_exec_ms   = (t->run_count > 0) ? (t->total_exec_ms / t->run_count) : 0;
    status->last_error    = t->last_error;
    (void)osal_mutex_unlock(g_lock);
    return OWL_OK;
}

int task_count(void)
{
    int i, c = 0;
    if (!g_inited) return OWL_ERR_STATE;
    (void)osal_mutex_lock(g_lock, OSAL_WAIT_FOREVER);
    for (i = 0; i < MAX_TASKS; i++) {
        if (g_tasks[i].used) c++;
    }
    (void)osal_mutex_unlock(g_lock);
    return c;
}

/* ---------------- 外部调度器预留接口 ---------------- */

int task_manager_set_scheduler(const task_sched_ops_t *ops)
{
    if (!g_inited) return OWL_ERR_STATE;
    g_sched = ops;
    return OWL_OK;
}

/**
 * @file    ads_bridge.c
 * @brief   线程安全 ADS 桥接层实现。
 *
 * 所有对单线程 scheduler_t 核心的访问均由 osal_mutex_t lock 串行化，
 * 并通过每任务 depth-1 许可队列将实际执行顺序与 pick_next() 决策对齐。
 * 说明：当前执行粒度为单次完整回调（非函数内抢占）；exec_ms 为壁钟耗时。
 */
#include "ads_bridge.h"
#include <string.h>

#define PERMIT_STOP             0u
#define PERMIT_GO               1u
#define PERMIT_REJECT           2u
#define BRIDGE_PERMIT_POLL_MS   10u
#define BRIDGE_DEINIT_RETRY_MAX 20u

static const ads_params_t k_bridge_default_params = {
    1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u
};

static int time_reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

static int find_slot_locked(const ads_bridge_t *b, uint16_t task_id)
{
    int i;
    for (i = 0; i < b->task_count; ++i) {
        if (b->task_ids[i] == task_id) return i;
    }
    return -1;
}

static void bridge_event_sink(void *user, const exec_log_t *ev)
{
    ads_bridge_t *b = (ads_bridge_t *)user;
    int slot;
    if (b == NULL || ev == NULL) return;
    if (ev->event == LOG_EVT_COMPLETE) {
        b->diag.completed++;
    } else if (ev->event == LOG_EVT_MISS) {
        b->diag.misses++;
        if (b->in_release != 0u && ev->task_id == b->release_task_id) {
            b->last_release_dropped = 1u;
        }
        slot = find_slot_locked(b, ev->task_id);
        if (slot >= 0 && b->waiting[slot] != 0u) {
            b->pending_reject[slot] = 1u;
        }
    } else if (ev->event == LOG_EVT_OVERRUN) {
        b->diag.overruns++;
        slot = find_slot_locked(b, ev->task_id);
        if (slot >= 0 && b->waiting[slot] != 0u) {
            b->pending_reject[slot] = 1u;
        }
    }
}

static void flush_pending_rejects_locked(ads_bridge_t *b)
{
    int i;
    uint8_t rej_tok = PERMIT_REJECT;
    for (i = 0; i < b->task_count; ++i) {
        if (b->pending_reject[i] == 0u) continue;
        if (b->waiting[i] == 0u || b->permit_q[i] == NULL) {
            b->pending_reject[i] = 0u;
            continue;
        }
        if (osal_queue_send(b->permit_q[i], &rej_tok, 0u) == OWL_OK) {
            b->pending_reject[i] = 0u;
            b->waiting[i] = 0u;
            b->diag.expired_waiters++;
        } else {
            b->diag.permit_send_failures++;
        }
    }
}

static void maybe_feedback_locked(ads_bridge_t *b, uint32_t now_ms)
{
    load_stats_t st;
    if (b->cfg.feedback_window_ms == 0u) return;
    if (!time_reached(now_ms, b->next_feedback_ms)) return;
    if (scheduler_collect_stats(b->sched, now_ms, &st) == OWL_OK) {
        b->last_window = st;
        b->has_last_window = 1u;
        b->ops->on_feedback(b->sched, &st);
    }
    b->diag.feedback_windows++;
    do {
        b->next_feedback_ms += b->cfg.feedback_window_ms;
    } while (time_reached(now_ms, b->next_feedback_ms));
}

static int wake_all_waiters_locked(ads_bridge_t *b)
{
    int i;
    int remaining = 0;
    uint8_t stop_tok = PERMIT_STOP;
    for (i = 0; i < b->task_count; ++i) {
        if (b->waiting[i] == 0u) {
            b->pending_reject[i] = 0u;
            b->pending_go[i] = 0u;
            continue;
        }
        if (b->permit_q[i] != NULL &&
            osal_queue_send(b->permit_q[i], &stop_tok, 0u) == OWL_OK) {
            b->pending_reject[i] = 0u;
            b->pending_go[i] = 0u;
            b->waiting[i] = 0u;
        } else {
            b->diag.permit_send_failures++;
            remaining++;
        }
    }
    return remaining;
}

static void dispatch_next_locked(ads_bridge_t *b, uint32_t now_ms)
{
    int picked;
    int slot;
    uint8_t go_tok = PERMIT_GO;
    flush_pending_rejects_locked(b);
    if (b->active_running != 0u || b->stopping != 0u) return;

    picked = b->ops->pick_next(b->sched, now_ms);
    flush_pending_rejects_locked(b);
    if (picked <= 0) return;

    slot = find_slot_locked(b, (uint16_t)picked);
    if (slot < 0 || b->waiting[slot] == 0u || b->permit_q[slot] == NULL) {
        return;
    }
    b->active_running = 1u;
    b->active_task_id = (uint16_t)picked;
    if (osal_queue_send(b->permit_q[slot], &go_tok, 0u) == OWL_OK) {
        b->waiting[slot] = 0u;
        b->pending_go[slot] = 0u;
        b->diag.admitted++;
    } else {
        b->pending_go[slot] = 1u;
        b->diag.permit_send_failures++;
    }
}

static int bridge_on_task_ready(uint16_t task_id, void *ctx)
{
    ads_bridge_t *b = (ads_bridge_t *)ctx;
    uint32_t now_ms;
    int slot;
    int rc;
    osal_queue_t *pq = NULL;
    uint8_t tok = 0u;
    uint8_t stale = 0u;

    if (b == NULL || b->initialized == 0u) return OWL_ERR_STATE;

    rc = osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;

    if (b->stopping != 0u) {
        (void)osal_mutex_unlock(b->lock);
        return OWL_ERR_STATE;
    }
    slot = find_slot_locked(b, task_id);
    if (slot < 0 || b->permit_q[slot] == NULL) {
        (void)osal_mutex_unlock(b->lock);
        return OWL_ERR_PARAM;
    }

    now_ms = osal_time_now_ms();
    maybe_feedback_locked(b, now_ms);

    pq = b->permit_q[slot];
    while (osal_queue_recv(pq, &stale, 0u) == OWL_OK) {
        /* drain any leftover token from an earlier cycle */
    }
    b->pending_reject[slot] = 0u;
    b->pending_go[slot] = 0u;

    b->release_task_id = task_id;
    b->in_release = 1u;
    b->last_release_dropped = 0u;
    b->ops->on_release(b->sched, task_id, now_ms);
    b->in_release = 0u;
    b->release_task_id = 0u;
    flush_pending_rejects_locked(b);

    if (b->last_release_dropped != 0u) {
        b->diag.rejected++;
        (void)osal_mutex_unlock(b->lock);
        return OWL_ERR_FULL;
    }

    b->waiting[slot] = 1u;
    dispatch_next_locked(b, now_ms);
    (void)osal_mutex_unlock(b->lock);

    for (;;) {
        rc = osal_queue_recv(pq, &tok, BRIDGE_PERMIT_POLL_MS);
        if (rc == OWL_OK) {
            if (tok == PERMIT_GO) return OWL_OK;
            if (tok == PERMIT_REJECT) return OWL_ERR_TIMEOUT;
            return OWL_ERR_STATE;
        }
        if (osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER) != OWL_OK) {
            return OWL_ERR_STATE;
        }
        if (osal_queue_recv(pq, &tok, 0u) == OWL_OK) {
            if (b->stopping != 0u && tok == PERMIT_GO) {
                if (b->active_running != 0u && b->active_task_id == task_id) {
                    b->active_running = 0u;
                    b->active_task_id = 0u;
                }
                (void)osal_mutex_unlock(b->lock);
                return OWL_ERR_STATE;
            }
            (void)osal_mutex_unlock(b->lock);
            if (tok == PERMIT_GO) return OWL_OK;
            if (tok == PERMIT_REJECT) return OWL_ERR_TIMEOUT;
            return OWL_ERR_STATE;
        }
        if (b->stopping != 0u) {
            b->waiting[slot] = 0u;
            b->pending_reject[slot] = 0u;
            if (b->pending_go[slot] != 0u) {
                b->pending_go[slot] = 0u;
                if (b->active_running != 0u && b->active_task_id == task_id) {
                    b->active_running = 0u;
                    b->active_task_id = 0u;
                }
            }
            (void)osal_mutex_unlock(b->lock);
            return OWL_ERR_STATE;
        }
        if (b->pending_reject[slot] != 0u) {
            b->pending_reject[slot] = 0u;
            b->waiting[slot] = 0u;
            b->diag.expired_waiters++;
            (void)osal_mutex_unlock(b->lock);
            return OWL_ERR_TIMEOUT;
        }
        if (b->pending_go[slot] != 0u) {
            b->pending_go[slot] = 0u;
            b->waiting[slot] = 0u;
            b->diag.admitted++;
            (void)osal_mutex_unlock(b->lock);
            return OWL_OK;
        }
        if (rc != OWL_ERR_TIMEOUT) {
            uint32_t err_now = osal_time_now_ms();
            b->waiting[slot] = 0u;
            b->diag.permit_recv_failures++;
            b->ops->on_slice_end(b->sched, task_id, UINT32_MAX, err_now);
            flush_pending_rejects_locked(b);
            dispatch_next_locked(b, err_now);
            (void)osal_mutex_unlock(b->lock);
            return rc;
        }
        {
            uint32_t poll_now = osal_time_now_ms();
            maybe_feedback_locked(b, poll_now);
            dispatch_next_locked(b, poll_now);
        }
        (void)osal_mutex_unlock(b->lock);
    }
}

static void bridge_on_task_done(uint16_t task_id, uint32_t exec_ms, void *ctx)
{
    ads_bridge_t *b = (ads_bridge_t *)ctx;
    uint32_t now_ms;
    uint32_t slice = (exec_ms == 0u) ? 1u : exec_ms;
    if (b == NULL || b->initialized == 0u) return;

    if (osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER) != OWL_OK) return;
    now_ms = osal_time_now_ms();
    b->diag.callbacks_done++;
    b->ops->on_slice_end(b->sched, task_id, slice, now_ms);
    b->ops->on_job_complete(b->sched, task_id, now_ms);
    flush_pending_rejects_locked(b);
    maybe_feedback_locked(b, now_ms);
    if (b->active_running != 0u && b->active_task_id == task_id) {
        b->active_running = 0u;
        b->active_task_id = 0u;
    }
    dispatch_next_locked(b, now_ms);
    (void)osal_mutex_unlock(b->lock);
}

static uint32_t bridge_get_period_ms(uint16_t task_id, void *ctx)
{
    ads_bridge_t *b = (ads_bridge_t *)ctx;
    ads_task_param_t eff;
    uint32_t period = 0u;
    if (b == NULL || b->initialized == 0u) return 0u;

    if (osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER) != OWL_OK) return 0u;
    if (scheduler_get_effective_param(b->sched, task_id, &eff) == OWL_OK) {
        period = eff.period_ms;
    }
    (void)osal_mutex_unlock(b->lock);
    return period;
}

static void destroy_permit_queues(ads_bridge_t *b)
{
    int i;
    for (i = 0; i < (int)SCHED_MAX_TASKS; ++i) {
        if (b->permit_q[i] != NULL) {
            osal_queue_destroy(b->permit_q[i]);
            b->permit_q[i] = NULL;
        }
    }
}

int ads_bridge_init(ads_bridge_t *b, sched_policy_t policy,
                    const ads_task_param_t *tasks, int task_count,
                    const ads_params_t *params)
{
    int i;
    int rc;
    if (b == NULL || tasks == NULL || task_count < 1 ||
        task_count > (int)SCHED_MAX_TASKS) {
        return OWL_ERR_PARAM;
    }
    if (b->initialized != 0u) return OWL_ERR_STATE;

    memset(b, 0, sizeof(*b));
    b->cfg = (params != NULL) ? *params : k_bridge_default_params;
    b->lock = osal_mutex_create();
    if (b->lock == NULL) return OWL_ERR_NOMEM;

    b->task_count = task_count;
    for (i = 0; i < task_count; ++i) {
        b->task_ids[i] = tasks[i].task_id;
        b->permit_q[i] = osal_queue_create(sizeof(uint8_t), 1u);
        if (b->permit_q[i] == NULL) {
            destroy_permit_queues(b);
            osal_mutex_destroy(b->lock);
            b->lock = NULL;
            return OWL_ERR_NOMEM;
        }
    }

    b->sched = scheduler_create(policy);
    if (b->sched == NULL) {
        destroy_permit_queues(b);
        osal_mutex_destroy(b->lock);
        b->lock = NULL;
        return OWL_ERR_FULL;
    }
    b->ops = scheduler_get_ops(b->sched);
    if (b->ops == NULL) {
        scheduler_destroy(b->sched);
        b->sched = NULL;
        destroy_permit_queues(b);
        osal_mutex_destroy(b->lock);
        b->lock = NULL;
        return OWL_ERR_STATE;
    }
    rc = b->ops->init(b->sched, tasks, task_count, &b->cfg);
    if (rc != OWL_OK) {
        scheduler_destroy(b->sched);
        b->sched = NULL;
        destroy_permit_queues(b);
        osal_mutex_destroy(b->lock);
        b->lock = NULL;
        return rc;
    }
    (void)scheduler_set_event_sink(b->sched, bridge_event_sink, b);
    b->policy = policy;
    b->next_feedback_ms = osal_time_now_ms() + b->cfg.feedback_window_ms;
    b->task_ops.name = b->ops->name;
    b->task_ops.on_task_ready = bridge_on_task_ready;
    b->task_ops.on_task_done = bridge_on_task_done;
    b->task_ops.ctx = b;
    b->task_ops.get_period_ms = bridge_get_period_ms;
    b->initialized = 1u;
    return OWL_OK;
}

void ads_bridge_shutdown(ads_bridge_t *b)
{
    if (b == NULL || b->initialized == 0u || b->lock == NULL) return;
    if (osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER) != OWL_OK) return;
    b->stopping = 1u;
    (void)wake_all_waiters_locked(b);
    (void)osal_mutex_unlock(b->lock);
}

void ads_bridge_deinit(ads_bridge_t *b)
{
    osal_mutex_t *lk;
    int remaining;
    uint32_t retries;
    if (b == NULL || b->initialized == 0u) return;
    lk = b->lock;
    if (lk != NULL && osal_mutex_lock(lk, OSAL_WAIT_FOREVER) != OWL_OK) {
        return;
    }
    b->stopping = 1u;
    remaining = wake_all_waiters_locked(b);
    for (retries = 0u; remaining > 0 && retries < BRIDGE_DEINIT_RETRY_MAX; ++retries) {
        if (lk != NULL) (void)osal_mutex_unlock(lk);
        osal_sleep_ms(BRIDGE_PERMIT_POLL_MS);
        if (lk != NULL && osal_mutex_lock(lk, OSAL_WAIT_FOREVER) != OWL_OK) {
            return;
        }
        remaining = wake_all_waiters_locked(b);
    }
    if (remaining > 0) {
        /* 仍有等待者未能确认退出，不销毁许可队列和互斥锁以避免悬空访问。 */
        if (lk != NULL) (void)osal_mutex_unlock(lk);
        return;
    }
    if (b->sched != NULL) {
        (void)scheduler_set_event_sink(b->sched, NULL, NULL);
        scheduler_destroy(b->sched);
        b->sched = NULL;
    }
    destroy_permit_queues(b);
    b->initialized = 0u;
    b->lock = NULL;
    if (lk != NULL) {
        (void)osal_mutex_unlock(lk);
        osal_mutex_destroy(lk);
    }
}

const task_sched_ops_t *ads_bridge_ops(const ads_bridge_t *b)
{
    if (b == NULL || b->initialized == 0u) return NULL;
    return &b->task_ops;
}

int ads_bridge_get_stats(ads_bridge_t *b, load_stats_t *out)
{
    int rc;
    if (b == NULL || out == NULL) return OWL_ERR_PARAM;
    if (b->initialized == 0u) return OWL_ERR_STATE;
    rc = osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    rc = scheduler_collect_stats(b->sched, osal_time_now_ms(), out);
    (void)osal_mutex_unlock(b->lock);
    return rc;
}

int ads_bridge_get_diag(ads_bridge_t *b, ads_bridge_diag_t *out)
{
    int rc;
    if (b == NULL || out == NULL) return OWL_ERR_PARAM;
    if (b->initialized == 0u) return OWL_ERR_STATE;
    rc = osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    *out = b->diag;
    (void)osal_mutex_unlock(b->lock);
    return OWL_OK;
}

int ads_bridge_get_last_window(ads_bridge_t *b, load_stats_t *out, uint8_t *has_out)
{
    int rc;
    if (b == NULL || out == NULL) return OWL_ERR_PARAM;
    if (b->initialized == 0u) return OWL_ERR_STATE;
    rc = osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    if (b->has_last_window != 0u) {
        *out = b->last_window;
    } else {
        memset(out, 0, sizeof(*out));
    }
    if (has_out != NULL) *has_out = b->has_last_window;
    (void)osal_mutex_unlock(b->lock);
    return OWL_OK;
}

int ads_bridge_get_effective_period(ads_bridge_t *b, uint16_t task_id,
                                    uint32_t *period_ms_out)
{
    ads_task_param_t eff;
    int rc;
    if (b == NULL || period_ms_out == NULL) return OWL_ERR_PARAM;
    if (b->initialized == 0u) return OWL_ERR_STATE;
    rc = osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    if (rc != OWL_OK) return rc;
    rc = scheduler_get_effective_param(b->sched, task_id, &eff);
    (void)osal_mutex_unlock(b->lock);
    if (rc == OWL_OK) *period_ms_out = eff.period_ms;
    return rc;
}

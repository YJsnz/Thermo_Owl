/**
 * @file    ads_bridge.c
 * @brief   线程安全 ADS 桥接层实现。
 *
 * 所有对单线程 scheduler_t 核心的访问均由 osal_mutex_t lock 串行化，
 * 可安全挂载到 task_manager 的 9 条独立线程上。
 */
#include "ads_bridge.h"
#include <string.h>

static const ads_params_t k_bridge_default_params = {
    1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u
};

static int time_reached(uint32_t now, uint32_t target)
{
    return (int32_t)(now - target) >= 0;
}

static void bridge_event_sink(void *user, const exec_log_t *ev)
{
    ads_bridge_t *b = (ads_bridge_t *)user;
    if (b == NULL || ev == NULL) return;
    if (ev->event == LOG_EVT_MISS) {
        b->last_release_dropped = 1u;
        b->diag.misses++;
    } else if (ev->event == LOG_EVT_OVERRUN) {
        b->diag.overruns++;
    }
}

static void maybe_feedback_locked(ads_bridge_t *b, uint32_t now_ms)
{
    load_stats_t st;
    if (!time_reached(now_ms, b->next_feedback_ms)) return;
    if (scheduler_collect_stats(b->sched, now_ms, &st) == OWL_OK) {
        b->ops->on_feedback(b->sched, &st);
    }
    b->diag.feedback_windows++;
    do {
        b->next_feedback_ms += b->cfg.feedback_window_ms;
    } while (time_reached(now_ms, b->next_feedback_ms));
}

static int bridge_on_task_ready(uint16_t task_id, void *ctx)
{
    ads_bridge_t *b = (ads_bridge_t *)ctx;
    uint32_t now_ms;
    int rc = OWL_OK;
    if (b == NULL || b->initialized == 0u) return OWL_OK;

    (void)osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    now_ms = osal_time_now_ms();
    maybe_feedback_locked(b, now_ms);
    b->last_release_dropped = 0u;
    b->ops->on_release(b->sched, task_id, now_ms);
    if (b->last_release_dropped != 0u) {
        b->diag.rejected++;
        rc = OWL_ERR_FULL;
    } else {
        (void)b->ops->pick_next(b->sched, now_ms);
        b->diag.admitted++;
        rc = OWL_OK;
    }
    (void)osal_mutex_unlock(b->lock);
    return rc;
}

static void bridge_on_task_done(uint16_t task_id, uint32_t exec_ms, void *ctx)
{
    ads_bridge_t *b = (ads_bridge_t *)ctx;
    uint32_t now_ms;
    uint32_t slice = (exec_ms == 0u) ? 1u : exec_ms;
    if (b == NULL || b->initialized == 0u) return;

    (void)osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    now_ms = osal_time_now_ms();
    b->ops->on_slice_end(b->sched, task_id, slice, now_ms);
    b->ops->on_job_complete(b->sched, task_id, now_ms);
    maybe_feedback_locked(b, now_ms);
    b->diag.completed++;
    (void)osal_mutex_unlock(b->lock);
}

static uint32_t bridge_get_period_ms(uint16_t task_id, void *ctx)
{
    ads_bridge_t *b = (ads_bridge_t *)ctx;
    ads_task_param_t eff;
    uint32_t period = 0u;
    if (b == NULL || b->initialized == 0u) return 0u;

    (void)osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    if (scheduler_get_effective_param(b->sched, task_id, &eff) == OWL_OK) {
        period = eff.period_ms;
    }
    (void)osal_mutex_unlock(b->lock);
    return period;
}

int ads_bridge_init(ads_bridge_t *b, sched_policy_t policy,
                    const ads_task_param_t *tasks, int task_count,
                    const ads_params_t *params)
{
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

    b->sched = scheduler_create(policy);
    if (b->sched == NULL) {
        osal_mutex_destroy(b->lock);
        b->lock = NULL;
        return OWL_ERR_FULL;
    }
    b->ops = scheduler_get_ops(b->sched);
    if (b->ops == NULL) {
        scheduler_destroy(b->sched);
        osal_mutex_destroy(b->lock);
        b->sched = NULL;
        b->lock = NULL;
        return OWL_ERR_STATE;
    }
    rc = b->ops->init(b->sched, tasks, task_count, &b->cfg);
    if (rc != OWL_OK) {
        scheduler_destroy(b->sched);
        osal_mutex_destroy(b->lock);
        b->sched = NULL;
        b->lock = NULL;
        return rc;
    }
    (void)scheduler_set_event_sink(b->sched, bridge_event_sink, b);
    b->policy = policy;
    b->next_feedback_ms = osal_time_now_ms() + b->cfg.feedback_window_ms;
    b->task_ops.name = b->ops->name;
    b->task_ops.on_task_ready = bridge_on_task_ready;
    b->task_ops.on_task_done = bridge_on_task_done;
    b->task_ops.get_period_ms = bridge_get_period_ms;
    b->task_ops.ctx = b;
    b->initialized = 1u;
    return OWL_OK;
}

void ads_bridge_deinit(ads_bridge_t *b)
{
    if (b == NULL || b->initialized == 0u) return;
    if (b->lock != NULL) (void)osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    if (b->sched != NULL) {
        (void)scheduler_set_event_sink(b->sched, NULL, NULL);
        scheduler_destroy(b->sched);
        b->sched = NULL;
    }
    b->initialized = 0u;
    if (b->lock != NULL) {
        osal_mutex_t *lk = b->lock;
        b->lock = NULL;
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
    (void)osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    rc = scheduler_collect_stats(b->sched, osal_time_now_ms(), out);
    (void)osal_mutex_unlock(b->lock);
    return rc;
}

int ads_bridge_get_diag(ads_bridge_t *b, ads_bridge_diag_t *out)
{
    if (b == NULL || out == NULL) return OWL_ERR_PARAM;
    if (b->initialized == 0u) return OWL_ERR_STATE;
    (void)osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    *out = b->diag;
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
    (void)osal_mutex_lock(b->lock, OSAL_WAIT_FOREVER);
    rc = scheduler_get_effective_param(b->sched, task_id, &eff);
    (void)osal_mutex_unlock(b->lock);
    if (rc == OWL_OK) *period_ms_out = eff.period_ms;
    return rc;
}

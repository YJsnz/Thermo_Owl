#include <string.h>
#include "sched_internal.h"

static scheduler_t g_pool[SCHED_MAX_INSTANCES];

static scheduler_t *find_slot(const scheduler_t *s)
{
    uint32_t i;
    if (s == NULL) return NULL;
    for (i = 0u; i < SCHED_MAX_INSTANCES; ++i)
        if (s == &g_pool[i] && g_pool[i].in_use != 0u)
            return &g_pool[i];
    return NULL;
}

sched_impl_t *sched_impl_from_public(scheduler_t *s)
{
    scheduler_t *slot = find_slot(s);
    return slot != NULL ? &slot->impl : NULL;
}

const sched_impl_t *sched_impl_from_public_const(const scheduler_t *s)
{
    scheduler_t *slot = find_slot(s);
    return slot != NULL ? &slot->impl : NULL;
}

int sched_find_task_index(const sched_impl_t *impl, uint16_t task_id)
{
    uint8_t i;
    if (impl == NULL || task_id == 0u || task_id > TASK_ID_COUNT) return -1;
    for (i = 0u; i < impl->task_count; ++i)
        if (impl->initial[i].task_id == task_id) return (int)i;
    return -1;
}

const scheduler_ops_t *sched_ops_for_policy(sched_policy_t policy)
{
    if (policy == SCHED_FIFO) return &sched_fifo_ops;
    if (policy == SCHED_FIXED_PRIO) return &sched_fp_ops;
    if (policy == SCHED_EDF) return &sched_edf_ops;
    if (policy == SCHED_ADS) return &sched_ads_ops;
    return NULL;
}

void sched_emit_event(sched_impl_t *impl, uint32_t time_ms, uint16_t task_id,
                      log_event_t event, uint32_t executed_ms,
                      uint32_t deadline_ms, uint32_t budget_ms)
{
    exec_log_t ev;
    uint32_t remaining;
    if (impl == NULL || impl->event_sink == NULL) return;
    remaining = (executed_ms >= budget_ms) ? 0u : (budget_ms - executed_ms);
    ev.time_ms = time_ms;
    ev.task_id = task_id;
    ev.event = event;
    ev.exec_ms = executed_ms;
    ev.deadline_ms = deadline_ms;
    ev.budget_left = remaining > (uint32_t)INT32_MAX
                         ? INT32_MAX : (int32_t)remaining;
    impl->event_sink(impl->event_user, &ev);
}

scheduler_t *scheduler_create(sched_policy_t policy)
{
    uint32_t i;
    const scheduler_ops_t *ops = sched_ops_for_policy(policy);
    if (ops == NULL) return NULL;
    for (i = 0u; i < SCHED_MAX_INSTANCES; ++i) {
        if (g_pool[i].in_use == 0u) {
            memset(&g_pool[i], 0, sizeof(g_pool[i]));
            g_pool[i].in_use = 1u;
            g_pool[i].impl.policy = policy;
            g_pool[i].impl.ops = ops;
            return &g_pool[i];
        }
    }
    return NULL;
}

void scheduler_destroy(scheduler_t *s)
{
    scheduler_t *slot = find_slot(s);
    if (slot == NULL) return;
    if (slot->impl.initialized != 0u && slot->impl.ops != NULL)
        slot->impl.ops->deinit(slot);
    memset(slot, 0, sizeof(*slot));
}

const scheduler_ops_t *scheduler_get_ops(scheduler_t *s)
{
    scheduler_t *slot = find_slot(s);
    return slot != NULL ? slot->impl.ops : NULL;
}

int scheduler_collect_stats(scheduler_t *s, uint32_t now_ms, load_stats_t *out)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    uint8_t i;
    uint64_t util = 0u;
    if (s == NULL || out == NULL) return OWL_ERR_PARAM;
    if (impl == NULL || impl->initialized == 0u) return OWL_ERR_STATE;
    memset(out, 0, sizeof(*out));
    out->now_ms = now_ms;
    out->window_ms = now_ms - impl->window_start_ms;
    for (i = 0u; i < impl->task_count; ++i)
        util += ((uint64_t)impl->effective[i].budget_ms * 1000u) /
                impl->effective[i].period_ms;
    out->utilization_pm = util > UINT32_MAX ? UINT32_MAX : (uint32_t)util;
    out->total_jobs = impl->window_total_jobs;
    out->completed_jobs = impl->window_completed_jobs;
    out->miss_jobs = impl->window_miss_jobs;
    out->overrun_jobs = impl->window_overrun_jobs;
    out->dropped_jobs = impl->window_dropped_jobs;
    if (out->total_jobs != 0u) {
        out->miss_rate_pm = (uint32_t)(((uint64_t)out->miss_jobs * 1000u) /
                                      out->total_jobs);
        out->overrun_rate_pm = (uint32_t)(((uint64_t)out->overrun_jobs * 1000u) /
                                         out->total_jobs);
    }
    out->ready_q_len = impl->heap_size;
    if (impl->ready_q_samples != 0u)
        out->avg_ready_q_x100 = (uint32_t)((impl->ready_q_len_acc * 100u) /
                                           impl->ready_q_samples);
    out->context_switches = impl->context_switches;
    if (out->window_ms > 0u) {
        uint64_t mu = ((uint64_t)impl->window_exec_ms * 1000u) / out->window_ms;
        out->measured_util_pm = mu > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)mu;
    } else {
        out->measured_util_pm = 0u;
    }
    out->high_miss_jobs = impl->window_high_miss_jobs;
    return OWL_OK;
}

int scheduler_get_effective_param(scheduler_t *s, uint16_t task_id,
                                  ads_task_param_t *out)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    int index;
    if (s == NULL || out == NULL || task_id == 0u || task_id > TASK_ID_COUNT)
        return OWL_ERR_PARAM;
    if (impl == NULL || impl->initialized == 0u) return OWL_ERR_STATE;
    index = sched_find_task_index(impl, task_id);
    if (index < 0) return OWL_ERR_PARAM;
    *out = impl->effective[index];
    return OWL_OK;
}

int scheduler_set_event_sink(scheduler_t *s, sched_event_sink_t sink, void *user)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    if (s == NULL || impl == NULL) return OWL_ERR_PARAM;
    if (impl->initialized == 0u) return OWL_ERR_STATE;
    impl->event_sink = sink;
    impl->event_user = (sink == NULL) ? NULL : user;
    return OWL_OK;
}

int scheduler_abort_job(scheduler_t *s, uint16_t task_id, uint32_t now_ms)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    int index;
    job_t *job;
    if (s == NULL || task_id == 0u || task_id > TASK_ID_COUNT)
        return OWL_ERR_PARAM;
    if (impl == NULL || impl->initialized == 0u) return OWL_ERR_STATE;
    index = sched_find_task_index(impl, task_id);
    if (index < 0) return OWL_ERR_PARAM;
    job = &impl->jobs[index];
    if (job->state != JOB_STATE_READY && job->state != JOB_STATE_RUNNING)
        return OWL_OK;
    if (impl->heap_pos[index] >= 0) {
        (void)sched_heap_remove(impl, (uint8_t)index);
    }
    job->state = JOB_STATE_DROPPED;
    impl->window_miss_jobs += 1u;
    impl->window_dropped_jobs += 1u;
    if ((int)task_id == impl->last_running_task)
        impl->last_running_task = -1;
    sched_emit_event(impl, now_ms, task_id, LOG_EVT_MISS,
                     job->executed_ms, job->deadline_ms, job->budget_ms);
    sched_common_sample_ready_q(impl);
    if (job->criticality == CRIT_HIGH) {
        impl->window_high_miss_jobs += 1u;
        if (impl->policy == SCHED_ADS &&
            (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) != 0u)
            ads_enter_hi_mode(impl, now_ms);
    }
    return OWL_OK;
}

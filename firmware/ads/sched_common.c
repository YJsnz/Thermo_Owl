#include <string.h>
#include "sched_internal.h"

static const ads_params_t g_defaults = {
    1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u
};

static int validate_cfg(const ads_params_t *cfg, const ads_task_param_t *tasks,
                        int n)
{
    uint32_t min_budget = UINT32_MAX;
    uint32_t max_period = 0u;
    int i;
    if (cfg->quantum_ms == 0u || cfg->feedback_window_ms == 0u ||
        cfg->alpha_pct < 1u || cfg->alpha_pct > 100u ||
        cfg->beta_pct < 100u ||
        cfg->miss_th_pm > 1000u || cfg->recover_th_pm > 1000u ||
        cfg->recover_miss_th_pm > 1000u || cfg->recover_windows == 0u ||
        cfg->recover_step_pct < 100u)
        return 0;
    for (i = 0; i < n; ++i) {
        if (tasks[i].budget_ms < min_budget) min_budget = tasks[i].budget_ms;
        if (tasks[i].period_ms > max_period) max_period = tasks[i].period_ms;
    }
    if (cfg->budget_min_ms > 0u && cfg->budget_min_ms > min_budget) return 0;
    if (cfg->period_max_ms > 0u && cfg->period_max_ms < max_period) return 0;
    return 1;
}

int sched_common_init(scheduler_t *s, const ads_task_param_t *tasks, int n,
                      const ads_params_t *cfg)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    ads_params_t candidate;
    uint8_t i, j;
    if (impl == NULL) return OWL_ERR_PARAM;
    if (impl->initialized != 0u) return OWL_ERR_STATE;
    if (tasks == NULL || n < 1 || n > (int)SCHED_MAX_TASKS) return OWL_ERR_PARAM;
    candidate = (cfg == NULL) ? g_defaults : *cfg;
    for (i = 0u; i < (uint8_t)n; ++i) {
        const ads_task_param_t *t = &tasks[i];
        if (t->task_id == 0u || t->task_id > TASK_ID_COUNT ||
            t->period_ms == 0u || t->deadline_ms == 0u ||
            t->deadline_ms > t->period_ms || t->budget_ms == 0u ||
            t->budget_ms > t->period_ms || t->priority < 0 || t->priority > 31 ||
            (t->criticality != CRIT_LOW && t->criticality != CRIT_MID &&
             t->criticality != CRIT_HIGH))
            return OWL_ERR_PARAM;
        for (j = 0u; j < i; ++j)
            if (tasks[j].task_id == t->task_id) return OWL_ERR_PARAM;
    }
    if (!validate_cfg(&candidate, tasks, n)) return OWL_ERR_PARAM;

    /* Commit only after every field has passed validation. */
    impl->cfg = candidate;
    memset(&impl->v2_cfg, 0, sizeof(impl->v2_cfg));
    impl->task_count = (uint8_t)n;
    for (i = 0u; i < (uint8_t)n; ++i) {
        impl->initial[i] = tasks[i];
        impl->effective[i] = tasks[i];
        impl->suppressed[i] = 0u;
        memset(&impl->jobs[i], 0, sizeof(impl->jobs[i]));
    }
    for (; i < SCHED_MAX_TASKS; ++i) {
        memset(&impl->initial[i], 0, sizeof(impl->initial[i]));
        memset(&impl->effective[i], 0, sizeof(impl->effective[i]));
        memset(&impl->jobs[i], 0, sizeof(impl->jobs[i]));
        impl->suppressed[i] = 0u;
    }
    sched_heap_clear(impl);
    impl->last_running_task = -1;
    impl->next_job_id = 1u;
    impl->window_start_ms = 0u;
    impl->window_total_jobs = 0u;
    impl->window_completed_jobs = 0u;
    impl->window_miss_jobs = 0u;
    impl->window_overrun_jobs = 0u;
    impl->window_dropped_jobs = 0u;
    impl->window_suppressed_jobs = 0u;
    impl->window_exec_ms = 0u;
    impl->window_high_miss_jobs = 0u;
    impl->ewma_util_pm = 0u;
    impl->ready_q_len_acc = 0u;
    impl->ready_q_samples = 0u;
    impl->context_switches = 0u;
    impl->ads_recover_count = 0u;
    impl->ads_in_recovery = 0u;
    impl->ads_hi_mode = 0u;
    impl->ewma_initialized = 0u;
    impl->initialized = 1u;
    return OWL_OK;
}

void sched_common_deinit(scheduler_t *s)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    if (impl == NULL) return;
    impl->initialized = 0u;
    impl->task_count = 0u;
    impl->event_sink = NULL;
    impl->event_user = NULL;
    impl->strategy_cmp = NULL;
    impl->ads_recover_count = 0u;
    impl->ads_in_recovery = 0u;
    impl->ads_hi_mode = 0u;
    impl->ewma_initialized = 0u;
    impl->window_exec_ms = 0u;
    impl->window_high_miss_jobs = 0u;
    impl->ewma_util_pm = 0u;
    memset(&impl->v2_cfg, 0, sizeof(impl->v2_cfg));
    sched_heap_clear(impl);
}

void sched_common_feedback(scheduler_t *s, const load_stats_t *stats)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    if (impl == NULL || impl->initialized == 0u) return;
    if (stats != NULL) impl->window_start_ms = stats->now_ms;
    impl->window_total_jobs = 0u;
    impl->window_completed_jobs = 0u;
    impl->window_miss_jobs = 0u;
    impl->window_overrun_jobs = 0u;
    impl->window_dropped_jobs = 0u;
    impl->window_suppressed_jobs = 0u;
    impl->window_exec_ms = 0u;
    impl->window_high_miss_jobs = 0u;
    impl->ready_q_len_acc = 0u;
    impl->ready_q_samples = 0u;
}

/* Saturate uint64_t to uint32_t without wrap-around. */
static uint32_t sat_u32(uint64_t v)
{
    return v > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)v;
}

static uint32_t sat_add_u32(uint32_t a, uint32_t b)
{
    return sat_u32((uint64_t)a + (uint64_t)b);
}

/*
 * In-heap invariant for a READY/RUNNING slot: heap_pos is non-negative,
 * within heap_size, and the heap entry at that position points back to the
 * slot itself (bidirectional mapping consistency).
 */
static int job_in_heap(const sched_impl_t *impl, uint8_t index)
{
    int8_t pos = impl->heap_pos[index];
    if (pos < 0) return 0;
    if ((uint8_t)pos >= impl->heap_size) return 0;
    return impl->heap[(uint8_t)pos] == index;
}

/* Remove a slot after the in-heap invariant and heap_size decrement checks. */
static int heap_remove_checked(sched_impl_t *impl, uint8_t index)
{
    uint8_t h0;
    if (!job_in_heap(impl, index)) return 0;
    h0 = impl->heap_size;
    if (sched_heap_remove(impl, index) == 0) return 0;
    if (impl->heap_size != (uint8_t)(h0 - 1u)) return 0;
    return 1;
}

void sched_common_sample_ready_q(sched_impl_t *impl)
{
    uint64_t add;
    if (impl == NULL) {
        return;
    }
    if (impl->ready_q_samples == UINT32_MAX) {
        return; /* Freeze: no more samples/accumulation, prevents wrap-around. */
    }
    add = (uint64_t)impl->heap_size;
    if (impl->ready_q_len_acc > UINT64_MAX - add) {
        impl->ready_q_len_acc = UINT64_MAX; /* Explicit saturation. */
    } else {
        impl->ready_q_len_acc += add;
    }
    impl->ready_q_samples += 1u;
}

void sched_common_on_release(scheduler_t *s, uint16_t task_id, uint32_t release_ms)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    int index;
    job_t prev;
    uint32_t prev_next_job_id;
    int had_prev_unfinished;
    job_t fresh;

    if (impl == NULL || impl->initialized == 0u) return;
    index = sched_find_task_index(impl, task_id);
    if (index < 0) return;

    /* Snapshot the previous job before touching any field. */
    prev = impl->jobs[index];
    prev_next_job_id = impl->next_job_id;
    had_prev_unfinished = (prev.state == JOB_STATE_READY ||
                           prev.state == JOB_STATE_RUNNING) ? 1 : 0;
    if (had_prev_unfinished) {
        /* Old unfinished job leaves the heap without sampling (defensive). */
        if (!heap_remove_checked(impl, (uint8_t)index)) return;
    }

    memset(&fresh, 0, sizeof(fresh));
    fresh.job_id = impl->next_job_id++;
    fresh.task_id = task_id;
    fresh.priority = impl->effective[index].priority;
    fresh.criticality = impl->effective[index].criticality;
    fresh.release_ms = release_ms;
    fresh.deadline_ms = sat_u32((uint64_t)release_ms +
                                (uint64_t)impl->effective[index].deadline_ms);
    if (impl->policy == SCHED_ADS &&
        (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) != 0u &&
        fresh.criticality == CRIT_HIGH &&
        impl->ads_hi_mode == 0u) {
        uint32_t scale = impl->v2_cfg.vd_scale_pct != 0u ? impl->v2_cfg.vd_scale_pct : 75u;
        uint64_t vrel = ((uint64_t)impl->effective[index].deadline_ms * scale) / 100u;
        if (vrel < 1u) vrel = 1u;
        fresh.vdeadline_ms = sat_u32((uint64_t)release_ms + vrel);
    } else {
        fresh.vdeadline_ms = fresh.deadline_ms;
    }
    fresh.budget_ms = impl->effective[index].budget_ms;
    fresh.executed_ms = 0u;
    fresh.state = JOB_STATE_READY;

    impl->window_total_jobs += 1u;
    impl->jobs[index] = fresh;

    /*
     * Q-15 / ADS admission rejection: while suppressed, a newly released
     * CRIT_LOW job goes directly to DROPPED (never enters the heap). The new
     * job already counted in total_jobs; count miss+dropped once, emit RELEASE
     * and then MISS for this same job (old overwritten job, if any, emits its
     * MISS between them). No ready-queue sampling for a rejected release.
     */
    if (impl->suppressed[index] != 0u && fresh.criticality == CRIT_LOW) {
        impl->jobs[index].state = JOB_STATE_DROPPED;
        impl->window_miss_jobs += 1u;
        impl->window_dropped_jobs += 1u;
        impl->window_suppressed_jobs += 1u;
        sched_emit_event(impl, release_ms, task_id, LOG_EVT_RELEASE, 0u,
                         fresh.deadline_ms, fresh.budget_ms);
        if (had_prev_unfinished) {
            impl->window_miss_jobs += 1u;
            impl->window_dropped_jobs += 1u;
            if ((int)prev.task_id == impl->last_running_task)
                impl->last_running_task = -1;
            sched_emit_event(impl, release_ms, prev.task_id, LOG_EVT_MISS,
                             prev.executed_ms, prev.deadline_ms, prev.budget_ms);
        }
        sched_emit_event(impl, release_ms, task_id, LOG_EVT_MISS, 0u,
                         fresh.deadline_ms, fresh.budget_ms);
        return;
    }

    if (sched_heap_push(impl, (uint8_t)index) == 0) {
        /* Internal invariant broken: roll back step 3 writes and stop. */
        impl->jobs[index] = prev;
        impl->window_total_jobs -= 1u;
        impl->next_job_id = prev_next_job_id;
        return;
    }

    sched_emit_event(impl, release_ms, task_id, LOG_EVT_RELEASE, 0u,
                     fresh.deadline_ms, fresh.budget_ms);

    if (had_prev_unfinished) {
        impl->window_miss_jobs += 1u;
        impl->window_dropped_jobs += 1u;
        if ((int)prev.task_id == impl->last_running_task)
            impl->last_running_task = -1;
        sched_emit_event(impl, release_ms, prev.task_id, LOG_EVT_MISS,
                         prev.executed_ms, prev.deadline_ms, prev.budget_ms);
        if (prev.criticality == CRIT_HIGH) {
            impl->window_high_miss_jobs += 1u;
            if (impl->policy == SCHED_ADS &&
                (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) != 0u)
                ads_enter_hi_mode(impl, release_ms);
        }
    }

    sched_common_sample_ready_q(impl);
}

int sched_common_pick_next(scheduler_t *s, uint32_t now_ms)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    uint8_t i;
    uint8_t cand;

    if (impl == NULL || impl->initialized == 0u) return -1;

    /*
     * Pass 1: validate every READY/RUNNING slot is in the heap with a
     * consistent bidirectional mapping. Validation only, no side effects.
     */
    for (i = 0u; i < impl->task_count; ++i) {
        job_state_t st = impl->jobs[i].state;
        if ((st == JOB_STATE_READY || st == JOB_STATE_RUNNING) &&
            !job_in_heap(impl, i))
            return -1;
    }

    /*
     * Pass 2: expire jobs by ascending slot index (Q-13). Sample immediately
     * after each successful removal (R-09 option B). Jobs that hit their
     * deadline become DROPPED/MISS; jobs whose budget is already exhausted
     * without an intervening on_job_complete become OVERRUN and must not be
     * scheduled again.
     */
    {
        int trigger_hi_mode = 0;
        for (i = 0u; i < impl->task_count; ++i) {
            uint8_t h0;
            int expired;
            int exhausted;
            if (impl->jobs[i].state != JOB_STATE_READY &&
                impl->jobs[i].state != JOB_STATE_RUNNING)
                continue;
            expired = (now_ms >= impl->jobs[i].deadline_ms);
            exhausted = (!expired && impl->jobs[i].executed_ms >= impl->jobs[i].budget_ms);
            if (!expired && !exhausted) continue;
            if (!job_in_heap(impl, i)) return -1;
            h0 = impl->heap_size;
            if (sched_heap_remove(impl, i) == 0 ||
                impl->heap_size != (uint8_t)(h0 - 1u))
                return -1;
            sched_common_sample_ready_q(impl);
            if (expired) {
                impl->jobs[i].state = JOB_STATE_DROPPED;
                impl->window_miss_jobs += 1u;
                impl->window_dropped_jobs += 1u;
                if (impl->jobs[i].criticality == CRIT_HIGH) {
                    impl->window_high_miss_jobs += 1u;
                    if (impl->policy == SCHED_ADS &&
                        (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) != 0u)
                        trigger_hi_mode = 1;
                }
                sched_emit_event(impl, now_ms, impl->jobs[i].task_id, LOG_EVT_MISS,
                                 impl->jobs[i].executed_ms, impl->jobs[i].deadline_ms,
                                 impl->jobs[i].budget_ms);
            } else {
                impl->jobs[i].state = JOB_STATE_OVERRUN;
                impl->window_miss_jobs += 1u;
                impl->window_overrun_jobs += 1u;
                if (impl->jobs[i].criticality == CRIT_HIGH) {
                    impl->window_high_miss_jobs += 1u;
                    if (impl->policy == SCHED_ADS &&
                        (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) != 0u)
                        trigger_hi_mode = 1;
                }
                sched_emit_event(impl, now_ms, impl->jobs[i].task_id, LOG_EVT_OVERRUN,
                                 impl->jobs[i].executed_ms, impl->jobs[i].deadline_ms,
                                 impl->jobs[i].budget_ms);
            }
            if ((int)impl->jobs[i].task_id == impl->last_running_task)
                impl->last_running_task = -1;
        }
        if (trigger_hi_mode) {
            ads_enter_hi_mode(impl, now_ms);
        }
    }

    if (impl->heap_size == 0u) return -1;

    cand = impl->heap[0];
    if ((int)impl->jobs[cand].task_id == impl->last_running_task &&
        impl->jobs[cand].state == JOB_STATE_RUNNING)
        return (int)impl->jobs[cand].task_id;

    /* Logical scheduling switch only; no runtime preemption is implied. */
    if (impl->last_running_task != -1) {
        int old_index = sched_find_task_index(
            impl, (uint16_t)impl->last_running_task);
        if (old_index >= 0) {
            job_t *old = &impl->jobs[old_index];
            if (old->state == JOB_STATE_RUNNING &&
                now_ms < old->deadline_ms)
                sched_emit_event(impl, now_ms, old->task_id, LOG_EVT_PREEMPT,
                                 old->executed_ms, old->deadline_ms,
                                 old->budget_ms);
        }
    }

    impl->jobs[cand].state = JOB_STATE_RUNNING;
    impl->context_switches += 1u;
    impl->last_running_task = (int)impl->jobs[cand].task_id;
    sched_emit_event(impl, now_ms, impl->jobs[cand].task_id, LOG_EVT_START,
                     impl->jobs[cand].executed_ms,
                     impl->jobs[cand].deadline_ms,
                     impl->jobs[cand].budget_ms);
    return (int)impl->jobs[cand].task_id;
}

void sched_common_on_slice_end(scheduler_t *s, uint16_t task_id,
                               uint32_t slice_ms, uint32_t now_ms)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    int index;
    job_t *job;
    uint32_t new_exec;

    if (impl == NULL || impl->initialized == 0u || slice_ms == 0u) return;
    index = sched_find_task_index(impl, task_id);
    if (index < 0) return;

    job = &impl->jobs[index];
    if (job->state != JOB_STATE_READY && job->state != JOB_STATE_RUNNING)
        return;
    if (!job_in_heap(impl, (uint8_t)index)) return;

    impl->window_exec_ms = sat_add_u32(impl->window_exec_ms, slice_ms);
    new_exec = sat_add_u32(job->executed_ms, slice_ms);
    if (new_exec > job->budget_ms) {
        if (!heap_remove_checked(impl, (uint8_t)index)) return;
        job->executed_ms = new_exec;
        job->state = JOB_STATE_OVERRUN;
        impl->window_miss_jobs += 1u;
        impl->window_overrun_jobs += 1u;
        if (job->criticality == CRIT_HIGH) {
            impl->window_high_miss_jobs += 1u;
            if (impl->policy == SCHED_ADS &&
                (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) != 0u)
                ads_enter_hi_mode(impl, now_ms);
        }
        if ((int)task_id == impl->last_running_task)
            impl->last_running_task = -1;
        sched_emit_event(impl, now_ms, task_id, LOG_EVT_OVERRUN, new_exec,
                         job->deadline_ms, job->budget_ms);
        sched_common_sample_ready_q(impl);
    } else {
        job->executed_ms = new_exec;
        if (job->state == JOB_STATE_READY) job->state = JOB_STATE_RUNNING;
    }
}

void sched_common_on_job_complete(scheduler_t *s, uint16_t task_id,
                                  uint32_t now_ms)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    int index;
    job_t *job;

    if (impl == NULL || impl->initialized == 0u) return;
    index = sched_find_task_index(impl, task_id);
    if (index < 0) return;

    job = &impl->jobs[index];
    if (job->state != JOB_STATE_READY && job->state != JOB_STATE_RUNNING)
        return;
    if (!job_in_heap(impl, (uint8_t)index)) return;

    /* Both branches require the same checked removal before any state update. */
    if (!heap_remove_checked(impl, (uint8_t)index)) return;

    if (now_ms >= job->deadline_ms) {
        job->state = JOB_STATE_DROPPED;
        impl->window_miss_jobs += 1u;
        impl->window_dropped_jobs += 1u;
        if (job->criticality == CRIT_HIGH) {
            impl->window_high_miss_jobs += 1u;
            if (impl->policy == SCHED_ADS &&
                (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) != 0u)
                ads_enter_hi_mode(impl, now_ms);
        }
        if ((int)task_id == impl->last_running_task)
            impl->last_running_task = -1;
        sched_emit_event(impl, now_ms, task_id, LOG_EVT_MISS,
                         job->executed_ms, job->deadline_ms, job->budget_ms);
        sched_common_sample_ready_q(impl);
    } else {
        job->state = JOB_STATE_DONE;
        impl->window_completed_jobs += 1u;
        if ((int)task_id == impl->last_running_task)
            impl->last_running_task = -1;
        sched_emit_event(impl, now_ms, task_id, LOG_EVT_COMPLETE,
                         job->executed_ms, job->deadline_ms, job->budget_ms);
        sched_common_sample_ready_q(impl);
    }
}

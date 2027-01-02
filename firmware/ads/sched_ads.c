#include <string.h>
#include "sched_internal.h"

/*
 * ADS policy (M2-1C): EDF deadline/criticality/priority base order plus
 * overload compression, admission suppression and hysteresis recovery for
 * CRIT_LOW tasks only. All arithmetic is integer/fixed-point with uint64_t
 * intermediates and saturation back to uint32_t.
 */

void ads_v2_config_init_default(ads_v2_config_t *out)
{
    if (out == NULL) return;
    out->flags = ADS_FLAG_ENHANCED_ALL;
    out->ewma_alpha_pct = 25u;
    out->vd_scale_pct = 75u;
    out->severe_miss_th_pm = 200u;
}

int scheduler_set_ads_v2_config(scheduler_t *s, const ads_v2_config_t *cfg)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    if (s == NULL) return OWL_ERR_PARAM;
    if (impl == NULL || impl->initialized == 0u) return OWL_ERR_STATE;
    if (impl->policy != SCHED_ADS) return OWL_ERR_PARAM;
    if (impl->next_job_id != 1u || impl->heap_size != 0u) return OWL_ERR_STATE;
    if (cfg == NULL) {
        memset(&impl->v2_cfg, 0, sizeof(impl->v2_cfg));
        impl->ads_hi_mode = 0u;
        impl->ewma_initialized = 0u;
        impl->ewma_util_pm = 0u;
        return OWL_OK;
    }
    if ((cfg->flags & ~ADS_FLAG_ENHANCED_ALL) != 0u ||
        cfg->ewma_alpha_pct > 100u ||
        (cfg->vd_scale_pct != 0u &&
         (cfg->vd_scale_pct < 50u || cfg->vd_scale_pct > 99u)) ||
        cfg->severe_miss_th_pm > 1000u)
        return OWL_ERR_PARAM;
    impl->v2_cfg = *cfg;
    return OWL_OK;
}

static int ads_cmp(const sched_impl_t *impl, uint8_t lhs, uint8_t rhs)
{
    const job_t *a = &impl->jobs[lhs];
    const job_t *b = &impl->jobs[rhs];
    if (impl->ads_hi_mode != 0u && a->criticality != b->criticality)
        return (int)a->criticality > (int)b->criticality;
    if (a->vdeadline_ms != b->vdeadline_ms) return a->vdeadline_ms < b->vdeadline_ms;
    if (a->criticality != b->criticality)
        return (int)a->criticality > (int)b->criticality;
    if (a->priority != b->priority) return a->priority > b->priority;
    if (a->release_ms != b->release_ms) return a->release_ms < b->release_ms;
    if (a->job_id != b->job_id) return a->job_id < b->job_id;
    return lhs < rhs;
}

static int has_active_high_job(const sched_impl_t *impl)
{
    uint8_t i;
    for (i = 0u; i < impl->task_count; ++i) {
        if (impl->effective[i].criticality == CRIT_HIGH &&
            (impl->jobs[i].state == JOB_STATE_READY ||
             impl->jobs[i].state == JOB_STATE_RUNNING)) {
            return 1;
        }
    }
    return 0;
}

void ads_enter_hi_mode(sched_impl_t *impl, uint32_t now_ms)
{
    uint8_t i;
    if (impl == NULL || impl->policy != SCHED_ADS ||
        (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) == 0u ||
        impl->ads_hi_mode != 0u)
        return;
    impl->ads_hi_mode = 1u;
    for (i = 0u; i < impl->task_count; ++i) {
        if (impl->effective[i].criticality == CRIT_LOW) {
            impl->suppressed[i] = 1u;
            if (impl->jobs[i].state == JOB_STATE_READY ||
                impl->jobs[i].state == JOB_STATE_RUNNING) {
                if (impl->heap_pos[i] >= 0) {
                    (void)sched_heap_remove(impl, i);
                }
                impl->jobs[i].state = JOB_STATE_DROPPED;
                impl->window_miss_jobs += 1u;
                impl->window_dropped_jobs += 1u;
                if ((int)impl->jobs[i].task_id == impl->last_running_task)
                    impl->last_running_task = -1;
                sched_emit_event(impl, now_ms, impl->jobs[i].task_id, LOG_EVT_MISS,
                                 impl->jobs[i].executed_ms, impl->jobs[i].deadline_ms,
                                 impl->jobs[i].budget_ms);
                sched_common_sample_ready_q(impl);
            }
        } else if (impl->jobs[i].state == JOB_STATE_READY ||
                   impl->jobs[i].state == JOB_STATE_RUNNING) {
            impl->jobs[i].vdeadline_ms = impl->jobs[i].deadline_ms;
        }
    }
    sched_heap_rebuild(impl);
}

static uint32_t ads_utilization_pm(const sched_impl_t *impl)
{
    uint64_t util = 0u;
    uint8_t i;
    for (i = 0u; i < impl->task_count; ++i)
        util += ((uint64_t)impl->effective[i].budget_ms * 1000u) /
                impl->effective[i].period_ms;
    return util > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)util;
}

static uint32_t ads_utilization_with(const sched_impl_t *impl, uint8_t index,
                                     uint32_t budget_ms, uint32_t period_ms)
{
    uint64_t util = 0u;
    uint8_t i;
    for (i = 0u; i < impl->task_count; ++i) {
        uint32_t b = (i == index) ? budget_ms : impl->effective[i].budget_ms;
        uint32_t p = (i == index) ? period_ms : impl->effective[i].period_ms;
        util += ((uint64_t)b * 1000u) / p;
    }
    return util > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)util;
}

/* Collect CRIT_LOW task slots sorted by priority ascending, then slot index. */
static uint8_t collect_low_sorted(const sched_impl_t *impl, uint8_t *order)
{
    uint8_t i, j, n = 0u;
    for (i = 0u; i < impl->task_count; ++i)
        if (impl->effective[i].criticality == CRIT_LOW) order[n++] = i;
    for (i = 1u; i < n; ++i) {
        uint8_t key = order[i];
        j = i;
        while (j > 0u) {
            uint8_t prev = order[j - 1u];
            if (impl->effective[prev].priority < impl->effective[key].priority ||
                (impl->effective[prev].priority == impl->effective[key].priority &&
                 prev < key))
                break;
            order[j] = prev;
            --j;
        }
        order[j] = key;
    }
    return n;
}

static void ads_compress_low(sched_impl_t *impl)
{
    uint8_t order[SCHED_MAX_TASKS];
    uint8_t n = collect_low_sorted(impl, order);
    uint8_t k;
    for (k = 0u; k < n; ++k) {
        uint8_t i = order[k];
        uint32_t b0 = impl->initial[i].budget_ms;
        uint32_t b = impl->effective[i].budget_ms;
        uint32_t p = impl->effective[i].period_ms;
        uint32_t b_floor = 1u;
        uint32_t p_ceil = UINT32_MAX;
        uint32_t b_new, p_new;
        uint64_t scaled;
        if (impl->cfg.budget_min_ms != 0u) {
            b_floor = impl->cfg.budget_min_ms < b0
                          ? impl->cfg.budget_min_ms : b0;
            if (b_floor < 1u) b_floor = 1u;
        }
        if (impl->cfg.period_max_ms != 0u) p_ceil = impl->cfg.period_max_ms;
        scaled = ((uint64_t)b * (uint64_t)impl->cfg.alpha_pct) / 100u;
        b_new = scaled > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)scaled;
        if (b_new < b_floor) b_new = b_floor;
        scaled = ((uint64_t)p * (uint64_t)impl->cfg.beta_pct) / 100u;
        p_new = scaled > (uint64_t)p_ceil ? p_ceil : (uint32_t)scaled;
        if (p_new < p) p_new = p;
        if (b_new > p_new) b_new = p_new;
        impl->effective[i].budget_ms = b_new;
        impl->effective[i].period_ms = p_new;
        /* User-confirmed rule: stop remaining compression once U <= 1. */
        if (ads_utilization_pm(impl) <= 1000u) break;
    }
}

static void ads_recover_low(sched_impl_t *impl)
{
    uint8_t order[SCHED_MAX_TASKS];
    uint8_t n = collect_low_sorted(impl, order);
    uint8_t k;
    for (k = 0u; k < n; ++k) {
        uint8_t i = order[k];
        uint32_t b = impl->effective[i].budget_ms;
        uint32_t p = impl->effective[i].period_ms;
        uint32_t b0 = impl->initial[i].budget_ms;
        uint32_t p0 = impl->initial[i].period_ms;
        uint32_t b_new, p_new;
        uint64_t scaled;
        if (b >= b0 && p <= p0) continue; /* not compressed */
        scaled = ((uint64_t)b * (uint64_t)impl->cfg.recover_step_pct + 99u) / 100u;
        b_new = scaled > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)scaled;
        if (b_new > b0) b_new = b0;
        if (b < b0 && b_new <= b) {
            uint32_t inc = (b == UINT32_MAX) ? UINT32_MAX : (b + 1u);
            b_new = inc < b0 ? inc : b0;
        }
        scaled = ((uint64_t)p * 100u +
                  (uint64_t)impl->cfg.recover_step_pct - 1u) /
                 (uint64_t)impl->cfg.recover_step_pct;
        p_new = scaled > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)scaled;
        if (p_new < p0) p_new = p0;
        if (p > p0 && p_new >= p) {
            uint32_t dec = (p == 0u) ? 0u : (p - 1u);
            p_new = dec > p0 ? dec : p0;
        }
        if (b_new > p_new) b_new = p_new;
        /* A step that would push utilization above 1 stops recovery this window. */
        if (ads_utilization_with(impl, i, b_new, p_new) > 1000u) break;
        impl->effective[i].budget_ms = b_new;
        impl->effective[i].period_ms = p_new;
        /* A task restored to (B0, P0) is skipped as uncompressed next window;
           that clears its recovery state without a separate per-task flag. */
    }
}

/* Collect CRIT_LOW task slots sorted by priority descending, then slot index. */
static uint8_t collect_low_sorted_desc(const sched_impl_t *impl, uint8_t *order)
{
    uint8_t i, j, n = 0u;
    for (i = 0u; i < impl->task_count; ++i)
        if (impl->effective[i].criticality == CRIT_LOW) order[n++] = i;
    for (i = 1u; i < n; ++i) {
        uint8_t key = order[i];
        j = i;
        while (j > 0u) {
            uint8_t prev = order[j - 1u];
            if (impl->effective[prev].priority > impl->effective[key].priority ||
                (impl->effective[prev].priority == impl->effective[key].priority &&
                 prev < key))
                break;
            order[j] = prev;
            --j;
        }
        order[j] = key;
    }
    return n;
}

static int ads_compress_low_graded(sched_impl_t *impl, int force_step)
{
    uint8_t order[SCHED_MAX_TASKS];
    uint8_t n = collect_low_sorted(impl, order);
    uint8_t k;
    int changed = 0;
    for (k = 0u; k < n; ++k) {
        uint8_t i = order[k];
        uint32_t b0 = impl->initial[i].budget_ms;
        uint32_t b = impl->effective[i].budget_ms;
        uint32_t p = impl->effective[i].period_ms;
        uint32_t b_floor = 1u;
        uint32_t p_ceil = UINT32_MAX;
        uint32_t b_new, p_new;
        uint64_t scaled;
        if (impl->cfg.budget_min_ms != 0u) {
            b_floor = impl->cfg.budget_min_ms < b0
                          ? impl->cfg.budget_min_ms : b0;
            if (b_floor < 1u) b_floor = 1u;
        }
        if (impl->cfg.period_max_ms != 0u) p_ceil = impl->cfg.period_max_ms;
        scaled = ((uint64_t)b * (uint64_t)impl->cfg.alpha_pct) / 100u;
        b_new = scaled > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)scaled;
        if (b_new < b_floor) b_new = b_floor;
        scaled = ((uint64_t)p * (uint64_t)impl->cfg.beta_pct) / 100u;
        p_new = scaled > (uint64_t)p_ceil ? p_ceil : (uint32_t)scaled;
        if (p_new < p) p_new = p;
        if (b_new > p_new) b_new = p_new;
        if (b_new != b || p_new != p) {
            impl->effective[i].budget_ms = b_new;
            impl->effective[i].period_ms = p_new;
            changed = 1;
            if (force_step) break;
        }
        if (!force_step && ads_utilization_pm(impl) <= 1000u) break;
    }
    return changed;
}

static void ads_recover_low_graded(sched_impl_t *impl, int use_measured_util)
{
    uint8_t order[SCHED_MAX_TASKS];
    uint8_t n = collect_low_sorted_desc(impl, order);
    uint8_t k;
    /* Smooth ramp-up: unsuppress the highest-priority suppressed CRIT_LOW task first. */
    for (k = 0u; k < n; ++k) {
        uint8_t i = order[k];
        if (impl->suppressed[i] != 0u) {
            impl->suppressed[i] = 0u;
            break;
        }
    }
    for (k = 0u; k < n; ++k) {
        uint8_t i = order[k];
        uint32_t b = impl->effective[i].budget_ms;
        uint32_t p = impl->effective[i].period_ms;
        uint32_t b0 = impl->initial[i].budget_ms;
        uint32_t p0 = impl->initial[i].period_ms;
        uint32_t b_new, p_new;
        uint64_t scaled;
        if (b >= b0 && p <= p0) continue;
        scaled = ((uint64_t)b * (uint64_t)impl->cfg.recover_step_pct + 99u) / 100u;
        b_new = scaled > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)scaled;
        if (b_new > b0) b_new = b0;
        if (b < b0 && b_new <= b) {
            uint32_t inc = (b == UINT32_MAX) ? UINT32_MAX : (b + 1u);
            b_new = inc < b0 ? inc : b0;
        }
        scaled = ((uint64_t)p * 100u +
                  (uint64_t)impl->cfg.recover_step_pct - 1u) /
                 (uint64_t)impl->cfg.recover_step_pct;
        p_new = scaled > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)scaled;
        if (p_new < p0) p_new = p0;
        if (p > p0 && p_new >= p) {
            uint32_t dec = (p == 0u) ? 0u : (p - 1u);
            p_new = dec > p0 ? dec : p0;
        }
        if (b_new > p_new) b_new = p_new;
        if (!use_measured_util || impl->ewma_util_pm >= (uint32_t)impl->cfg.recover_th_pm) {
            if (ads_utilization_with(impl, i, b_new, p_new) > 1000u) break;
        }
        impl->effective[i].budget_ms = b_new;
        impl->effective[i].period_ms = p_new;
    }
}

static void ads_on_feedback(scheduler_t *s, const load_stats_t *stats)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    uint8_t i;
    uint32_t suppressed_in_win;
    uint32_t eff_miss_rate_pm;
    int overloaded;
    int low_load;
    if (impl == NULL || impl->initialized == 0u) return;
    suppressed_in_win = impl->window_suppressed_jobs;
    sched_common_feedback(s, stats);
    if (stats == NULL) return;

    eff_miss_rate_pm = stats->miss_rate_pm;
    if (suppressed_in_win > 0u && stats->total_jobs > 0u) {
        uint32_t real_miss = (stats->miss_jobs > suppressed_in_win)
                                 ? (stats->miss_jobs - suppressed_in_win)
                                 : 0u;
        eff_miss_rate_pm = (uint32_t)(((uint64_t)real_miss * 1000u) /
                                      stats->total_jobs);
    }

    if (impl->v2_cfg.flags == 0u) {
        /* Legacy M2-1C behavior preserved unchanged when flags == 0. */
        overloaded = (stats->utilization_pm > 1000u) ||
                     (eff_miss_rate_pm > (uint32_t)impl->cfg.miss_th_pm) ||
                     (stats->ready_q_len > (uint32_t)impl->cfg.queue_th);
        if (overloaded) {
            impl->ads_recover_count = 0u;
            impl->ads_in_recovery = 0u;
            if (stats->utilization_pm > 1000u) ads_compress_low(impl);
            for (i = 0u; i < impl->task_count; ++i)
                if (impl->effective[i].criticality == CRIT_LOW)
                    impl->suppressed[i] = 1u;
            return;
        }

        low_load = (stats->utilization_pm < (uint32_t)impl->cfg.recover_th_pm) &&
                   (eff_miss_rate_pm < (uint32_t)impl->cfg.recover_miss_th_pm);
        if (!low_load) {
            impl->ads_recover_count = 0u;
            impl->ads_in_recovery = 0u;
            return;
        }
        if (impl->ads_recover_count < impl->cfg.recover_windows)
            impl->ads_recover_count += 1u;
        if (impl->ads_recover_count >= impl->cfg.recover_windows)
            impl->ads_in_recovery = 1u;
        if (impl->ads_in_recovery) {
            for (i = 0u; i < impl->task_count; ++i) impl->suppressed[i] = 0u;
            ads_recover_low(impl);
        }
        return;
    }

    /* Enhanced ADS v2 path. */
    {
        int use_measured = (impl->v2_cfg.flags & ADS_FLAG_MEASURED_UTIL) != 0u;
        int use_elastic = (impl->v2_cfg.flags & ADS_FLAG_ELASTIC_GRADED) != 0u;
        int use_vd = (impl->v2_cfg.flags & ADS_FLAG_EDF_VD) != 0u;
        uint32_t ctrl_util_pm = stats->utilization_pm;
        uint32_t severe_th = impl->v2_cfg.severe_miss_th_pm != 0u
                                 ? (uint32_t)impl->v2_cfg.severe_miss_th_pm
                                 : 200u;

        if (use_measured) {
            uint32_t alpha = impl->v2_cfg.ewma_alpha_pct != 0u
                                 ? (uint32_t)impl->v2_cfg.ewma_alpha_pct
                                 : 25u;
            if (impl->ewma_initialized == 0u) {
                impl->ewma_util_pm = stats->measured_util_pm;
                impl->ewma_initialized = 1u;
            } else {
                uint64_t next = ((uint64_t)alpha * (uint64_t)stats->measured_util_pm +
                                 (uint64_t)(100u - alpha) * (uint64_t)impl->ewma_util_pm) / 100u;
                impl->ewma_util_pm = next > (uint64_t)UINT32_MAX ? UINT32_MAX : (uint32_t)next;
            }
            ctrl_util_pm = impl->ewma_util_pm;
        }

        overloaded = (ctrl_util_pm > 1000u) ||
                     (!use_measured && stats->utilization_pm > 1000u) ||
                     (eff_miss_rate_pm > (uint32_t)impl->cfg.miss_th_pm) ||
                     (stats->ready_q_len > (uint32_t)impl->cfg.queue_th) ||
                     (stats->high_miss_jobs > 0u);
        if (overloaded) {
            impl->ads_recover_count = 0u;
            impl->ads_in_recovery = 0u;
            if (use_vd && (stats->high_miss_jobs > 0u || eff_miss_rate_pm >= severe_th)) {
                ads_enter_hi_mode(impl, stats->now_ms);
            }
            if (use_elastic) {
                int compressed = ads_compress_low_graded(
                    impl, (stats->utilization_pm <= 1000u) ? 1 : 0);
                if (stats->high_miss_jobs > 0u) {
                    for (i = 0u; i < impl->task_count; ++i)
                        if (impl->effective[i].criticality == CRIT_LOW)
                            impl->suppressed[i] = 1u;
                } else if (eff_miss_rate_pm >= severe_th || !compressed) {
                    uint8_t order[SCHED_MAX_TASKS];
                    uint8_t n = collect_low_sorted(impl, order);
                    uint8_t k;
                    for (k = 0u; k < n; ++k) {
                        if (impl->suppressed[order[k]] == 0u) {
                            impl->suppressed[order[k]] = 1u;
                            break;
                        }
                    }
                }
            } else {
                if (stats->utilization_pm > 1000u) ads_compress_low(impl);
                for (i = 0u; i < impl->task_count; ++i)
                    if (impl->effective[i].criticality == CRIT_LOW)
                        impl->suppressed[i] = 1u;
            }
            return;
        }

        low_load = (ctrl_util_pm < (uint32_t)impl->cfg.recover_th_pm) &&
                   (eff_miss_rate_pm < (uint32_t)impl->cfg.recover_miss_th_pm) &&
                   (stats->high_miss_jobs == 0u);
        if (!low_load) {
            impl->ads_recover_count = 0u;
            impl->ads_in_recovery = 0u;
            return;
        }
        if (impl->ads_recover_count < impl->cfg.recover_windows)
            impl->ads_recover_count += 1u;
        if (impl->ads_recover_count >= impl->cfg.recover_windows)
            impl->ads_in_recovery = 1u;
        if (impl->ads_in_recovery) {
            if (use_vd && impl->ads_hi_mode != 0u) {
                if (stats->high_miss_jobs != 0u || has_active_high_job(impl)) {
                    return;
                }
                impl->ads_hi_mode = 0u;
            }
            if (use_elastic) {
                ads_recover_low_graded(impl, use_measured);
            } else {
                for (i = 0u; i < impl->task_count; ++i) impl->suppressed[i] = 0u;
                ads_recover_low(impl);
            }
        }
    }
}

static int ads_init(scheduler_t *s, const ads_task_param_t *tasks, int n,
                    const ads_params_t *cfg)
{
    int rc = sched_common_init(s, tasks, n, cfg);
    sched_impl_t *impl;
    if (rc != OWL_OK) return rc;
    impl = sched_impl_from_public(s);
    if (impl == NULL) return OWL_ERR_PARAM;
    impl->strategy_cmp = ads_cmp;
    return OWL_OK;
}

const scheduler_ops_t sched_ads_ops = {
    "ADS",
    ads_init,
    sched_common_on_release,
    sched_common_pick_next,
    sched_common_on_slice_end,
    sched_common_on_job_complete,
    ads_on_feedback,
    sched_common_deinit
};

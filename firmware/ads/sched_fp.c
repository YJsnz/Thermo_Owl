#include "sched_internal.h"

static int fp_cmp(const sched_impl_t *impl, uint8_t lhs, uint8_t rhs)
{
    const job_t *a = &impl->jobs[lhs];
    const job_t *b = &impl->jobs[rhs];
    if (a->priority != b->priority) return a->priority > b->priority;
    if (a->release_ms != b->release_ms) return a->release_ms < b->release_ms;
    if (a->job_id != b->job_id) return a->job_id < b->job_id;
    return lhs < rhs;
}

static int fp_init(scheduler_t *s, const ads_task_param_t *tasks, int n,
                   const ads_params_t *cfg)
{
    int rc = sched_common_init(s, tasks, n, cfg);
    sched_impl_t *impl;
    if (rc != OWL_OK) return rc;
    impl = sched_impl_from_public(s);
    if (impl == NULL) return OWL_ERR_PARAM;
    impl->strategy_cmp = fp_cmp;
    return OWL_OK;
}

const scheduler_ops_t sched_fp_ops = {
    "Fixed-Priority",
    fp_init,
    sched_common_on_release,
    sched_common_pick_next,
    sched_common_on_slice_end,
    sched_common_on_job_complete,
    sched_common_feedback,
    sched_common_deinit
};

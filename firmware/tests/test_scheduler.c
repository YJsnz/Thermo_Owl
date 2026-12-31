#include <stdio.h>
#include <string.h>
#include "scheduler.h"
#include "sched_internal.h"

static int failures;
static unsigned checks;
static unsigned event_count;
static exec_log_t last_event;
static void event_capture(void *user, const exec_log_t *ev)
{
    unsigned *count = (unsigned *)user;
    ++(*count);
    ++event_count;
    last_event = *ev; /* copy by value: event pointer is callback-lifetime only */
}
#define CHECK(expr) do { ++checks; if (!(expr)) { \
    printf("[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #expr); ++failures; \
} } while (0)

static ads_task_param_t sample_tasks[] = {
    {TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH},
    {TASK_ID_ALGORITHM, 100u, 100u, 15u, 20, CRIT_MID},
    {TASK_ID_MONITOR, 1000u, 1000u, 10u, 8, CRIT_LOW}
};

static void test_public_lifecycle(void)
{
    scheduler_t *instances[SCHED_MAX_INSTANCES];
    scheduler_t *s;
    const scheduler_ops_t *ops;
    ads_task_param_t effective;
    load_stats_t stats;
    unsigned i;

    CHECK(scheduler_create((sched_policy_t)99) == NULL);
    for (i = 0; i < SCHED_MAX_INSTANCES; ++i) {
        instances[i] = scheduler_create((sched_policy_t)(i % 4u));
        CHECK(instances[i] != NULL);
    }
    CHECK(scheduler_create(SCHED_FIFO) == NULL);
    for (i = 0; i < SCHED_MAX_INSTANCES; ++i)
        CHECK(scheduler_get_ops(instances[i]) != NULL);
    CHECK(scheduler_create(SCHED_FIFO) == NULL); /* pool remains full */
    for (i = 0; i < SCHED_MAX_INSTANCES; ++i) scheduler_destroy(instances[i]);
    scheduler_destroy(NULL);
    scheduler_destroy(instances[0]); /* duplicate destroy is safe */

    s = scheduler_create(SCHED_EDF);
    CHECK(s != NULL);
    ops = scheduler_get_ops(s);
    CHECK(ops != NULL && ops->init != NULL && ops->on_feedback != NULL);
    CHECK(scheduler_collect_stats(s, 10u, &stats) == OWL_ERR_STATE);
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_ERR_STATE);
    CHECK(scheduler_get_effective_param(s, TASK_ID_SENSOR, &effective) == OWL_OK);
    CHECK(effective.period_ms == 100u && effective.budget_ms == 20u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &effective) == OWL_ERR_PARAM);
    CHECK(scheduler_get_effective_param(s, TASK_ID_SENSOR, NULL) == OWL_ERR_PARAM);
    CHECK(scheduler_collect_stats(s, 250u, &stats) == OWL_OK);
    CHECK(stats.now_ms == 250u && stats.window_ms == 250u);
    CHECK(stats.total_jobs == 0u && stats.ready_q_len == 0u);
    CHECK(stats.utilization_pm == 200u + 150u + 10u);
    ops->on_feedback(s, &stats);
    CHECK(scheduler_collect_stats(s, 300u, &stats) == OWL_OK);
    CHECK(stats.window_ms == 50u);
    event_count = 0u;
    {
        unsigned captured = 0u;
        sched_impl_t *impl = sched_impl_from_public(s);
        CHECK(scheduler_set_event_sink(s, event_capture, &captured) == OWL_OK);
        sched_emit_event(impl, 77u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 177u, 20u);
        CHECK(captured == 1u && event_count == 1u);
        CHECK(last_event.time_ms == 77u && last_event.task_id == TASK_ID_SENSOR);
        CHECK(last_event.event == LOG_EVT_RELEASE && last_event.deadline_ms == 177u);
        CHECK(last_event.budget_left == 20);
        CHECK(scheduler_set_event_sink(s, NULL, NULL) == OWL_OK);
        sched_emit_event(impl, 78u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 177u, 20u);
        CHECK(captured == 1u && event_count == 1u); /* unsubscribed: no callback */
        CHECK(scheduler_set_event_sink(s, event_capture, &captured) == OWL_OK);
        CHECK(captured == 1u); /* no replay on resubscribe */
    }
    scheduler_destroy(s);
    CHECK(scheduler_get_ops(s) == NULL);
}

static void test_init_validation(void)
{
    scheduler_t *s = scheduler_create(SCHED_FIFO);
    ads_task_param_t bad[SCHED_MAX_TASKS];
    ads_params_t cfg;
    const scheduler_ops_t *ops = scheduler_get_ops(s);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    CHECK(ops->init(s, NULL, 1, NULL) == OWL_ERR_PARAM);
    CHECK(ops->init(s, sample_tasks, 0, NULL) == OWL_ERR_PARAM);
    CHECK(ops->init(s, sample_tasks, 17, NULL) == OWL_ERR_PARAM);
    bad[1].task_id = bad[0].task_id;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].period_ms = 0u;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].deadline_ms = 101u;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].budget_ms = 0u;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].priority = 32;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].criticality = (criticality_t)9;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    cfg = (ads_params_t){0};
    CHECK(ops->init(s, bad, 3, &cfg) == OWL_ERR_PARAM);
    cfg = (ads_params_t){1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 21u, 0u};
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = (ads_params_t){1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 99u};
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK); /* failures were atomic */
    ops->deinit(s);
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
    scheduler_destroy(s);
}

static void test_heap(void)
{
    sched_impl_t impl;
    uint8_t out, i;
    memset(&impl, 0, sizeof(impl));
    sched_heap_clear(&impl);
    CHECK(sched_heap_pop(&impl, &out) == 0);
    for (i = 0; i < SCHED_MAX_TASKS; ++i) {
        impl.jobs[i].release_ms = (uint32_t)(SCHED_MAX_TASKS - i);
        impl.jobs[i].job_id = i + 1u;
        CHECK(sched_heap_push(&impl, i) == 1);
    }
    CHECK(impl.heap_size == SCHED_MAX_TASKS);
    CHECK(sched_heap_push(&impl, 0u) == 0);
    CHECK(sched_heap_remove(&impl, 7u) == 1);
    CHECK(impl.heap_pos[7] == -1);
    sched_heap_rebuild(&impl);
    CHECK(sched_heap_pop(&impl, &out) == 1 && out == 15u);
    while (sched_heap_pop(&impl, &out)) { /* drain */ }
    CHECK(impl.heap_size == 0u);
    for (i = 0; i < SCHED_MAX_TASKS; ++i) CHECK(impl.heap_pos[i] == -1);
    impl.jobs[0].release_ms = 5u; impl.jobs[0].job_id = 3u;
    impl.jobs[1].release_ms = 5u; impl.jobs[1].job_id = 1u;
    impl.jobs[2].release_ms = 5u; impl.jobs[2].job_id = 2u;
    CHECK(sched_heap_push(&impl, 0u) == 1);
    CHECK(sched_heap_push(&impl, 1u) == 1);
    CHECK(sched_heap_push(&impl, 2u) == 1);
    CHECK(sched_heap_pop(&impl, &out) == 1 && out == 1u);
}

/* ---- M2-1B S2 common helpers (FIFO/FP/EDF parameterized) ---- */
#define SEQ_CAPACITY 128u
static exec_log_t seq_log[SEQ_CAPACITY];
static unsigned seq_count;

static void seq_capture(void *user, const exec_log_t *ev)
{
    (void)user;
    if (seq_count < SEQ_CAPACITY) {
        seq_log[seq_count] = *ev; /* copy by value: callback-lifetime only */
        ++seq_count;
    }
}

static void seq_reset(void)
{
    seq_count = 0u;
}

static int seq_expect(unsigned idx, uint32_t time_ms, uint16_t task_id,
                      log_event_t event, uint32_t exec_ms,
                      uint32_t deadline_ms, int32_t budget_left)
{
    const exec_log_t *ev;
    if (idx >= seq_count) return 0;
    ev = &seq_log[idx];
    return ev->time_ms == time_ms && ev->task_id == task_id &&
           ev->event == event && ev->exec_ms == exec_ms &&
           ev->deadline_ms == deadline_ms && ev->budget_left == budget_left;
}

static scheduler_t *make_scheduler(sched_policy_t policy,
                                   const ads_task_param_t *tasks, int n,
                                   const ads_params_t *cfg)
{
    scheduler_t *s = scheduler_create(policy);
    const scheduler_ops_t *ops;
    if (s == NULL) return NULL;
    ops = scheduler_get_ops(s);
    if (ops == NULL || ops->init(s, tasks, n, cfg) != OWL_OK) {
        scheduler_destroy(s);
        return NULL;
    }
    seq_reset();
    if (scheduler_set_event_sink(s, seq_capture, NULL) != OWL_OK) {
        scheduler_destroy(s);
        return NULL;
    }
    return s;
}

static void check_state(scheduler_t *s, uint32_t now_ms,
                        uint32_t total, uint32_t completed, uint32_t miss,
                        uint32_t overrun, uint32_t dropped, uint32_t switches,
                        uint64_t acc, uint32_t samples, uint32_t avg,
                        uint32_t ready_q_len)
{
    sched_impl_t *impl = sched_impl_from_public(s);
    load_stats_t st;
    CHECK(impl != NULL);
    if (impl == NULL) return;
    CHECK(scheduler_collect_stats(s, now_ms, &st) == OWL_OK);
    CHECK(st.total_jobs == total);
    CHECK(st.completed_jobs == completed);
    CHECK(st.miss_jobs == miss);
    CHECK(st.overrun_jobs == overrun);
    CHECK(st.dropped_jobs == dropped);
    CHECK(st.context_switches == switches);
    CHECK(st.ready_q_len == ready_q_len);
    CHECK(impl->ready_q_len_acc == acc);
    CHECK(impl->ready_q_samples == samples);
    CHECK(st.avg_ready_q_x100 == avg);
}

static void test_common_safe_calls(sched_policy_t policy)
{
    scheduler_t *s = scheduler_create(policy);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;
    int last_before;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* C-01: uninitialized callbacks are safe and have no side effects. */
    last_before = impl->last_running_task;
    seq_reset();
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    CHECK(ops->pick_next(s, 100u) == -1);
    ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
    CHECK(seq_count == 0u);
    CHECK(impl->window_total_jobs == 0u && impl->heap_size == 0u);
    CHECK(impl->ready_q_len_acc == 0u && impl->ready_q_samples == 0u);
    CHECK(impl->last_running_task == last_before); /* C-01: unchanged */
    CHECK(scheduler_collect_stats(s, 110u, &st) == OWL_ERR_STATE);

    /* C-01: configured instance ignores task_id 0 and unconfigured IDs. */
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
    CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
    ops->on_release(s, 0u, 100u);
    ops->on_release(s, TASK_ID_GIMBAL, 100u);
    ops->on_slice_end(s, 0u, 5u, 105u);
    ops->on_slice_end(s, TASK_ID_GIMBAL, 5u, 105u);
    ops->on_job_complete(s, 0u, 105u);
    ops->on_job_complete(s, TASK_ID_GIMBAL, 105u);
    CHECK(ops->pick_next(s, 100u) == -1);
    CHECK(seq_count == 0u);
    check_state(s, 100u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
    CHECK(impl->last_running_task == -1);

    /* C-01: callbacks after deinit are safe and have no side effects. */
    ops->deinit(s);
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    CHECK(ops->pick_next(s, 100u) == -1);
    ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
    CHECK(seq_count == 0u);
    CHECK(impl->window_total_jobs == 0u && impl->heap_size == 0u);
    CHECK(impl->ready_q_len_acc == 0u && impl->ready_q_samples == 0u);
    CHECK(impl->last_running_task == -1);
    scheduler_destroy(s);
}

static void test_common_basic_chain(sched_policy_t policy)
{
    scheduler_t *s = make_scheduler(policy, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    int r;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* C-02: zero-length slice on READY and RUNNING is ignored. */
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
    CHECK(impl->jobs[0].state == JOB_STATE_READY);
    ops->on_slice_end(s, TASK_ID_SENSOR, 0u, 105u);
    CHECK(impl->jobs[0].state == JOB_STATE_READY);
    CHECK(impl->jobs[0].executed_ms == 0u);
    CHECK(seq_count == 1u);
    check_state(s, 105u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);

    /* C-03/C-15: release -> START -> idempotent pick -> slice -> COMPLETE. */
    r = ops->pick_next(s, 100u);
    CHECK(r == (int)TASK_ID_SENSOR);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
    CHECK(impl->jobs[0].state == JOB_STATE_RUNNING);
    CHECK(impl->context_switches == 1u);
    CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
    r = ops->pick_next(s, 100u); /* C-14(a): repeated pick is idempotent. */
    CHECK(r == (int)TASK_ID_SENSOR);
    CHECK(seq_count == 2u);
    CHECK(impl->context_switches == 1u);
    check_state(s, 100u, 1u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 100u, 1u);
    ops->on_slice_end(s, TASK_ID_SENSOR, 0u, 104u);
    CHECK(impl->jobs[0].executed_ms == 0u);
    CHECK(seq_count == 2u);
    ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u); /* under budget: no event */
    CHECK(impl->jobs[0].executed_ms == 5u);
    CHECK(seq_count == 2u);
    CHECK(impl->ready_q_len_acc == 1u && impl->ready_q_samples == 1u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 5u, 200u, 15));
    CHECK(impl->jobs[0].state == JOB_STATE_DONE);
    CHECK(impl->last_running_task == -1);
    check_state(s, 105u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);

    /* C-02/C-12: repeated callbacks on a terminal job are ignored. */
    ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 106u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 106u);
    CHECK(seq_count == 3u);
    CHECK(impl->jobs[0].state == JOB_STATE_DONE);
    check_state(s, 106u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);

    /* C-03/C-14(d): empty pick returns -1 without events or sampling. */
    r = ops->pick_next(s, 106u);
    CHECK(r == -1);
    CHECK(seq_count == 3u);
    CHECK(impl->last_running_task == -1);
    check_state(s, 106u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
    scheduler_destroy(s);
}

static void test_common_event_sink(sched_policy_t policy)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* C-04: sink == NULL keeps state/stats/sampling and emits no callbacks. */
    seq_reset();
    s = scheduler_create(policy);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        CHECK(ops != NULL && impl != NULL);
        if (ops != NULL && impl != NULL) {
            CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
            ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
            CHECK(ops->pick_next(s, 106u) == -1);
            CHECK(seq_count == 0u);
            check_state(s, 106u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
        }
        scheduler_destroy(s);
    }

    /* C-04: over-budget chain: RELEASE -> START -> OVERRUN. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 21u, 105u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 21u, 200u, 0));
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        check_state(s, 105u, 1u, 0u, 1u, 1u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-17: subscribe/unsubscribe/resubscribe never replays, and the
       subscription state does not alter stats or sampling. */
    s = scheduler_create(policy);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        CHECK(ops != NULL && impl != NULL);
        if (ops != NULL && impl != NULL) {
            seq_reset();
            CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            CHECK(seq_count == 0u); /* unsubscribed: no callbacks */
            CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
            CHECK(seq_count == 0u); /* no replay on subscribe */
            ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
            CHECK(seq_count == 1u);
            CHECK(seq_expect(0u, 105u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
            CHECK(scheduler_set_event_sink(s, NULL, NULL) == OWL_OK);
            ops->on_release(s, TASK_ID_ALGORITHM, 200u);
            CHECK(ops->pick_next(s, 200u) == (int)TASK_ID_ALGORITHM);
            CHECK(seq_count == 1u); /* unsubscribed: no callbacks */
            CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
            CHECK(seq_count == 1u); /* no replay on resubscribe */
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 210u);
            CHECK(seq_count == 2u);
            CHECK(seq_expect(1u, 210u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 300u, 15));
            check_state(s, 210u, 2u, 2u, 0u, 0u, 0u, 2u, 2u, 4u, 50u, 0u);
        }
        scheduler_destroy(s);
    }
}

static void test_common_overwrite(sched_policy_t policy)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* C-05: overwrite a READY job; old snapshot MISS follows new RELEASE. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_release(s, TASK_ID_SENSOR, 120u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 120u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 220u, 20));
        CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->jobs[0].job_id == 2u);
        CHECK(impl->jobs[0].release_ms == 120u && impl->jobs[0].deadline_ms == 220u);
        CHECK(impl->last_running_task == -1);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 0u, 2u, 2u, 100u, 1u);
        CHECK(ops->pick_next(s, 130u) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 4u);
        CHECK(seq_expect(3u, 130u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 220u, 20));
        CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
        check_state(s, 130u, 2u, 0u, 1u, 0u, 1u, 1u, 2u, 2u, 100u, 1u);
        scheduler_destroy(s);
    }

    /* C-06: overwrite a RUNNING job; no PREEMPT and no old COMPLETE. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_release(s, TASK_ID_SENSOR, 120u);
        CHECK(seq_count == 4u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 220u, 20));
        CHECK(seq_expect(3u, 120u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->last_running_task == -1);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 1u, 2u, 2u, 100u, 1u);
        CHECK(ops->pick_next(s, 120u) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 5u);
        CHECK(seq_expect(4u, 120u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 220u, 20));
        CHECK(impl->context_switches == 2u);
        CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 2u, 2u, 2u, 100u, 1u);
        scheduler_destroy(s);
    }

    /* C-07: overwrite after a terminal job: no extra MISS, sampling 1,0,1. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
        ops->on_release(s, TASK_ID_SENSOR, 200u);
        CHECK(seq_count == 4u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 5u, 200u, 15));
        CHECK(seq_expect(3u, 200u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 300u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->jobs[0].job_id == 2u);
        check_state(s, 200u, 2u, 1u, 0u, 0u, 0u, 1u, 2u, 3u, 66u, 1u);
        scheduler_destroy(s);
    }

    /* C-07 expiry path: cleanup then re-release; no extra old MISS. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 200u) == -1);
        ops->on_release(s, TASK_ID_SENSOR, 300u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(seq_expect(2u, 300u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 400u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->jobs[0].job_id == 2u);
        CHECK(impl->last_running_task == -1);
        check_state(s, 300u, 2u, 0u, 1u, 0u, 1u, 0u, 2u, 3u, 66u, 1u);
        scheduler_destroy(s);
    }
}

static void test_common_overwrite_overrun(sched_policy_t policy)
{
    scheduler_t *s = make_scheduler(policy, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    /* C-07 OVERRUN path: sampling is also 1,0,1 -> acc 2 / samples 3 / avg 66. */
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
    ops->on_slice_end(s, TASK_ID_SENSOR, 21u, 105u);
    ops->on_release(s, TASK_ID_SENSOR, 200u);
    CHECK(seq_count == 4u);
    CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
    CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
    CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 21u, 200u, 0));
    CHECK(seq_expect(3u, 200u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 300u, 20));
    CHECK(impl->jobs[0].state == JOB_STATE_READY);
    check_state(s, 200u, 2u, 0u, 1u, 1u, 0u, 1u, 2u, 3u, 66u, 1u);
    scheduler_destroy(s);
}

static void test_common_expire(sched_policy_t policy)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* C-08: READY job expires at now == deadline, single job. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 200u) == -1);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 2u, 50u, 0u);
        /* C-02/C-12: repeated callbacks on DROPPED are ignored. */
        ops->on_job_complete(s, TASK_ID_SENSOR, 201u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 1u, 202u);
        CHECK(seq_count == 2u);
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        check_state(s, 202u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-08: expired READY A while a non-expired B is present. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_release(s, TASK_ID_MONITOR, 100u);
        CHECK(ops->pick_next(s, 200u) == (int)TASK_ID_MONITOR);
        CHECK(seq_count == 4u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
        CHECK(seq_expect(2u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(seq_expect(3u, 200u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->jobs[2].state == JOB_STATE_RUNNING);
        CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
        check_state(s, 200u, 2u, 0u, 1u, 0u, 1u, 1u, 4u, 3u, 133u, 1u);
        scheduler_destroy(s);
    }

    /* C-09: RUNNING job expires at now == deadline, single job. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        CHECK(ops->pick_next(s, 200u) == -1);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-09: expired RUNNING A followed by a non-expired B. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_release(s, TASK_ID_MONITOR, 100u);
        CHECK(ops->pick_next(s, 200u) == (int)TASK_ID_MONITOR);
        CHECK(seq_count == 5u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
        CHECK(seq_expect(3u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(seq_expect(4u, 200u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->jobs[2].state == JOB_STATE_RUNNING);
        CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
        check_state(s, 200u, 2u, 0u, 1u, 0u, 1u, 2u, 4u, 3u, 133u, 1u);
        scheduler_destroy(s);
    }

    /* C-10: READY job completes at now >= deadline -> MISS/DROPPED. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 200u);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-10: RUNNING job completes at now >= deadline -> MISS/DROPPED. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 200u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 5u, 200u, 15));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }
}

static void test_common_overrun(sched_policy_t policy)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* C-11: slice exactly reaches budget. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 21u, 105u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 21u, 200u, 0));
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 105u, 1u, 0u, 1u, 1u, 0u, 1u, 1u, 2u, 50u, 0u);
        /* C-02/C-12: follow-up callbacks on OVERRUN are ignored. */
        ops->on_job_complete(s, TASK_ID_SENSOR, 106u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 1u, 107u);
        CHECK(seq_count == 3u);
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        check_state(s, 107u, 1u, 0u, 1u, 1u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-11: accumulated slice exceeds budget (no sampling for under-budget slice). */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
        CHECK(seq_count == 2u);
        CHECK(impl->jobs[0].executed_ms == 5u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 20u, 110u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 25u, 200u, 0));
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        CHECK(impl->jobs[0].executed_ms == 25u);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 110u, 1u, 0u, 1u, 1u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }
}

static void test_common_complete_normal(sched_policy_t policy)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* C-13: READY job completes normally without ever being picked. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 106u);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 106u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 106u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-13: RUNNING job completes normally after a partial slice. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 106u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 106u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 5u, 200u, 15));
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 106u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }
}

static void test_common_switch_after_terminal(sched_policy_t policy)
{
    scheduler_t *s = make_scheduler(policy, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);

    /* C-14(c): the previous RUNNING job finishes; the next pick selects
       another job with START only (no PREEMPT) and counts one switch. */
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    ops->on_release(s, TASK_ID_ALGORITHM, 100u);
    CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
    ops->on_job_complete(s, TASK_ID_SENSOR, 101u);
    CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_ALGORITHM);
    CHECK(seq_count == 5u);
    CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
    CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
    CHECK(seq_expect(2u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
    CHECK(seq_expect(3u, 101u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
    CHECK(seq_expect(4u, 101u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
    CHECK(impl->context_switches == 2u);
    CHECK(impl->last_running_task == (int)TASK_ID_ALGORITHM);
    check_state(s, 101u, 2u, 1u, 0u, 0u, 0u, 2u, 4u, 3u, 133u, 1u);
    scheduler_destroy(s);
}

static void test_common_stats_feedback(sched_policy_t policy)
{
    scheduler_t *s = make_scheduler(policy, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st1;
    load_stats_t st2;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);

    /* C-16: release A/B/C at the same now; FIFO/FP/EDF all select in
       SENSOR -> ALGORITHM -> MONITOR order for these sample_tasks. */
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    ops->on_release(s, TASK_ID_ALGORITHM, 100u);
    ops->on_release(s, TASK_ID_MONITOR, 100u);
    CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
    ops->on_job_complete(s, TASK_ID_SENSOR, 101u);
    CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_ALGORITHM);
    ops->on_job_complete(s, TASK_ID_ALGORITHM, 102u);
    CHECK(ops->pick_next(s, 102u) == (int)TASK_ID_MONITOR);
    ops->on_job_complete(s, TASK_ID_MONITOR, 103u);
    CHECK(ops->pick_next(s, 103u) == -1);
    CHECK(seq_count == 9u);
    CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
    CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
    CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
    CHECK(seq_expect(3u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
    CHECK(seq_expect(4u, 101u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
    CHECK(seq_expect(5u, 101u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
    CHECK(seq_expect(6u, 102u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 200u, 15));
    CHECK(seq_expect(7u, 102u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
    CHECK(seq_expect(8u, 103u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 1100u, 10));
    check_state(s, 300u, 3u, 3u, 0u, 0u, 0u, 3u, 9u, 6u, 150u, 0u);

    /* collect_stats is read-only: two consecutive calls are identical. */
    CHECK(scheduler_collect_stats(s, 300u, &st1) == OWL_OK);
    CHECK(scheduler_collect_stats(s, 300u, &st2) == OWL_OK);
    CHECK(memcmp(&st1, &st2, sizeof(st1)) == 0);
    CHECK(st1.window_ms == 300u);
    CHECK(st1.total_jobs == 3u && st1.completed_jobs == 3u);
    CHECK(st1.miss_jobs == 0u && st1.overrun_jobs == 0u && st1.dropped_jobs == 0u);
    CHECK(st1.miss_rate_pm == 0u && st1.overrun_rate_pm == 0u);
    CHECK(st1.utilization_pm == 360u);
    CHECK(st1.ready_q_len == 0u && st1.context_switches == 3u);
    CHECK(st1.dropped_jobs <= st1.miss_jobs);
    CHECK(st1.overrun_jobs <= st1.miss_jobs);

    /* on_feedback clears window counters and samples, keeps context_switches. */
    ops->on_feedback(s, &st1);
    CHECK(impl->window_start_ms == 300u);
    CHECK(impl->window_total_jobs == 0u && impl->window_completed_jobs == 0u);
    CHECK(impl->window_miss_jobs == 0u && impl->window_overrun_jobs == 0u);
    CHECK(impl->window_dropped_jobs == 0u);
    CHECK(impl->context_switches == 3u);
    CHECK(impl->ready_q_len_acc == 0u && impl->ready_q_samples == 0u);
    CHECK(scheduler_collect_stats(s, 350u, &st1) == OWL_OK);
    CHECK(st1.window_ms == 50u && st1.total_jobs == 0u);
    CHECK(st1.avg_ready_q_x100 == 0u && st1.context_switches == 3u);
    ops->on_release(s, TASK_ID_SENSOR, 350u);
    check_state(s, 350u, 1u, 0u, 0u, 0u, 0u, 3u, 1u, 1u, 100u, 1u);
    CHECK(scheduler_collect_stats(s, 350u, &st1) == OWL_OK);
    CHECK(st1.window_ms == 50u && st1.total_jobs == 1u);
    CHECK(st1.avg_ready_q_x100 == 100u);
    ops->deinit(s);
    scheduler_destroy(s);
}

static void test_common_reinit_policy(sched_policy_t policy)
{
    scheduler_t *s = scheduler_create(policy);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    ads_params_t bad_cfg;

    memset(&bad_cfg, 0, sizeof(bad_cfg)); /* quantum_ms == 0 is invalid */
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* C-20: invalid cfg fails with no state change and no sampling. */
    seq_reset();
    CHECK(ops->init(s, sample_tasks, 3, &bad_cfg) == OWL_ERR_PARAM);
    CHECK(impl->initialized == 0u && impl->heap_size == 0u);
    CHECK(impl->ready_q_len_acc == 0u && impl->ready_q_samples == 0u);
    CHECK(impl->window_total_jobs == 0u && seq_count == 0u);

    /* C-20: valid init activates strategy_cmp; one release samples 1/1/100. */
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
    CHECK(impl->strategy_cmp != NULL);
    CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
    seq_reset();
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    check_state(s, 100u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);
    ops->deinit(s);
    CHECK(impl->initialized == 0u && impl->strategy_cmp == NULL);
    CHECK(impl->heap_size == 0u && impl->event_sink == NULL);

    /* C-20: re-init clears samples and restores state; the policy key picks
       SENSOR at 120 (FIFO earlier release, FP higher priority, EDF earlier
       absolute deadline). */
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
    CHECK(impl->strategy_cmp != NULL);
    CHECK(impl->ready_q_len_acc == 0u && impl->ready_q_samples == 0u);
    CHECK(impl->window_total_jobs == 0u);
    CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
    seq_reset();
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    ops->on_release(s, TASK_ID_ALGORITHM, 120u);
    CHECK(ops->pick_next(s, 120u) == (int)TASK_ID_SENSOR);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
    CHECK(seq_expect(1u, 120u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 220u, 15));
    CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
    check_state(s, 120u, 2u, 0u, 0u, 0u, 0u, 1u, 3u, 2u, 150u, 2u);
    ops->deinit(s);

    /* C-20: re-init after deinit restarts sampling from 0 -> 1/1/100. */
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
    CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
    seq_reset();
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    check_state(s, 100u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);
    scheduler_destroy(s);
}

static void test_common_preempt_new_job(sched_policy_t policy)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* C-14(b): only FP/EDF. Under monotonic release FIFO has no better new
       job, so FIFO records N/A and is skipped without fabricating a result. */
    if (policy == SCHED_FIFO) {
        printf("[info] C-14(b): FIFO N/A (skipped)\n");
        return;
    }
    CHECK(policy == SCHED_FIXED_PRIO || policy == SCHED_EDF);
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* C-14(b): logical PREEMPT only; the displaced job stays RUNNING in heap. */
    ops->on_release(s, TASK_ID_MONITOR, 100u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
    CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_MONITOR);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(1u, 100u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
    CHECK(impl->context_switches == 1u);
    CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);

    ops->on_release(s, TASK_ID_SENSOR, 110u);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 210u, 20));
    CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_SENSOR);
    CHECK(seq_count == 5u);
    CHECK(seq_expect(3u, 110u, TASK_ID_MONITOR, LOG_EVT_PREEMPT, 0u, 1100u, 10));
    CHECK(seq_expect(4u, 110u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 210u, 20));
    CHECK(impl->jobs[2].state == JOB_STATE_RUNNING);
    CHECK(impl->jobs[0].state == JOB_STATE_RUNNING);
    CHECK(impl->heap_size == 2u);
    CHECK(impl->context_switches == 2u);
    CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
    check_state(s, 110u, 2u, 0u, 0u, 0u, 0u, 2u, 3u, 2u, 150u, 2u);
    scheduler_destroy(s);
}

static void test_common_multi_instance(void)
{
    scheduler_t *inst[4];
    sched_impl_t *impl[4];
    const scheduler_ops_t *ops;
    scheduler_t *s;
    sched_heap_cmp_t fp_cmp;
    sched_heap_cmp_t edf_cmp;
    int i;

    /* C-18: fill the pool with FIFO/FP/EDF/ADS and init each separately. */
    for (i = 0; i < 4; ++i) {
        inst[i] = scheduler_create((sched_policy_t)i);
        CHECK(inst[i] != NULL);
        impl[i] = sched_impl_from_public(inst[i]);
    }
    CHECK(scheduler_create(SCHED_FIFO) == NULL);
    if (inst[0] == NULL || inst[1] == NULL || inst[2] == NULL || inst[3] == NULL) {
        for (i = 0; i < 4; ++i) scheduler_destroy(inst[i]);
        return;
    }
    for (i = 0; i < 4; ++i) {
        ops = scheduler_get_ops(inst[i]);
        CHECK(ops != NULL && impl[i] != NULL);
        if (ops != NULL) CHECK(ops->init(inst[i], sample_tasks, 3, NULL) == OWL_OK);
        CHECK(scheduler_set_event_sink(inst[i], seq_capture, NULL) == OWL_OK);
    }
    fp_cmp = impl[1]->strategy_cmp;
    edf_cmp = impl[2]->strategy_cmp;
    CHECK(fp_cmp != NULL && edf_cmp != NULL);
    CHECK(impl[0]->strategy_cmp != fp_cmp && impl[0]->strategy_cmp != edf_cmp);
    CHECK(fp_cmp != edf_cmp);

    /* FIFO instance: real scheduling path samples 1/1/100. */
    ops = scheduler_get_ops(inst[0]);
    seq_reset();
    ops->on_release(inst[0], TASK_ID_SENSOR, 100u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
    CHECK(impl[0]->strategy_cmp != NULL);
    check_state(inst[0], 100u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);

    /* C-18 (S3): FP/EDF use the real scheduling path and sample 1/1/100. */
    for (i = 1; i < 3; ++i) {
        ops = scheduler_get_ops(inst[i]);
        seq_reset();
        ops->on_release(inst[i], TASK_ID_SENSOR, 100u);
        CHECK(seq_count == 1u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(impl[i]->strategy_cmp != NULL);
        check_state(inst[i], 100u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);
    }

    /* C-18 (S3): ADS uses the real EDF-base path and samples 1/1/100. */
    ops = scheduler_get_ops(inst[3]);
    seq_reset();
    ops->on_release(inst[3], TASK_ID_SENSOR, 100u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
    CHECK(impl[3]->strategy_cmp != NULL);
    CHECK(ops->pick_next(inst[3], 100u) == (int)TASK_ID_SENSOR);
    CHECK(seq_count == 2u);
    check_state(inst[3], 100u, 1u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 100u, 1u);

    /* FIFO instance is unaffected by the other three instances. */
    check_state(inst[0], 100u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);

    /* Destroy all four separately. */
    for (i = 0; i < 4; ++i) {
        ops = scheduler_get_ops(inst[i]);
        if (ops != NULL) ops->deinit(inst[i]);
        CHECK(impl[i]->initialized == 0u);
    }
    for (i = 0; i < 4; ++i) scheduler_destroy(inst[i]);

    /* C-18: rebuild a FIFO instance; no stale state, strategy_cmp set. */
    s = scheduler_create(SCHED_FIFO);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        CHECK(ops != NULL);
        if (ops != NULL) {
            CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
            CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
            CHECK(sched_impl_from_public(s)->strategy_cmp != NULL);
            CHECK(sched_impl_from_public(s)->strategy_cmp != fp_cmp);
            CHECK(sched_impl_from_public(s)->strategy_cmp != edf_cmp);
            CHECK(sched_impl_from_public(s)->ready_q_len_acc == 0u);
            CHECK(sched_impl_from_public(s)->ready_q_samples == 0u);
            check_state(s, 100u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
            seq_reset();
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            check_state(s, 100u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);
        }
        scheduler_destroy(s);
    }

    /* C-18: rebuild with another policy; new key, no stale state. */
    s = scheduler_create(SCHED_EDF);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        CHECK(ops != NULL);
        if (ops != NULL) {
            CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
            CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
            CHECK(sched_impl_from_public(s)->strategy_cmp == edf_cmp);
            CHECK(sched_impl_from_public(s)->ready_q_len_acc == 0u);
            CHECK(sched_impl_from_public(s)->ready_q_samples == 0u);
            check_state(s, 100u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u);
            seq_reset();
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            CHECK(seq_count == 1u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
            check_state(s, 100u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);
        }
        scheduler_destroy(s);
    }
}

static void test_common_saturation(sched_policy_t policy)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    const uint32_t near_max = UINT32_MAX - 10u;

    /* C-19: deadline saturates to UINT32_MAX (no wrap-around). */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, near_max);
        CHECK(impl->jobs[0].deadline_ms == UINT32_MAX);
        CHECK(seq_count == 1u);
        CHECK(seq_expect(0u, near_max, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, UINT32_MAX, 20));
        check_state(s, near_max, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);
        /* Saturated deadline: behaves as never-expiring before UINT32_MAX. */
        CHECK(ops->pick_next(s, near_max) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(1u, near_max, TASK_ID_SENSOR, LOG_EVT_START, 0u, UINT32_MAX, 20));
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, near_max + 5u);
        CHECK(seq_count == 2u);
        ops->on_job_complete(s, TASK_ID_SENSOR, near_max + 6u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(2u, near_max + 6u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 5u, UINT32_MAX, 15));
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        check_state(s, near_max + 6u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-19: on_job_complete exactly at deadline takes the expiry branch. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_job_complete(s, TASK_ID_SENSOR, 200u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }
}

static void test_common_multi_expire(sched_policy_t policy)
{
    static const ads_task_param_t partial[3] = {
        {TASK_ID_SENSOR, 100u, 20u, 20u, 24, CRIT_HIGH},
        {TASK_ID_ALGORITHM, 100u, 20u, 15u, 20, CRIT_MID},
        {TASK_ID_MONITOR, 100u, 100u, 10u, 8, CRIT_LOW}
    };
    static const ads_task_param_t all_exp[3] = {
        {TASK_ID_SENSOR, 100u, 20u, 20u, 24, CRIT_HIGH},
        {TASK_ID_ALGORITHM, 100u, 20u, 15u, 20, CRIT_MID},
        {TASK_ID_MONITOR, 100u, 20u, 10u, 8, CRIT_LOW}
    };
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* C-22 scenario 1: A, B expire; C survives.  Sampling 1,2,3,2,1. */
    s = make_scheduler(policy, partial, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_release(s, TASK_ID_ALGORITHM, 100u);
        ops->on_release(s, TASK_ID_MONITOR, 100u);
        CHECK(ops->pick_next(s, 130u) == (int)TASK_ID_MONITOR);
        CHECK(seq_count == 6u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 120u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 120u, 15));
        CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 200u, 10));
        CHECK(seq_expect(3u, 130u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 120u, 20));
        CHECK(seq_expect(4u, 130u, TASK_ID_ALGORITHM, LOG_EVT_MISS, 0u, 120u, 15));
        CHECK(seq_expect(5u, 130u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 200u, 10));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->jobs[1].state == JOB_STATE_DROPPED);
        CHECK(impl->jobs[2].state == JOB_STATE_RUNNING);
        CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
        check_state(s, 130u, 3u, 0u, 2u, 0u, 2u, 1u, 9u, 5u, 180u, 1u);
        scheduler_destroy(s);
    }

    /* C-22 scenario 2: A, B, C all expire.  Sampling 1,2,3,2,1,0. */
    s = make_scheduler(policy, all_exp, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_release(s, TASK_ID_ALGORITHM, 100u);
        ops->on_release(s, TASK_ID_MONITOR, 100u);
        CHECK(ops->pick_next(s, 130u) == -1);
        CHECK(seq_count == 6u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 120u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 120u, 15));
        CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 120u, 10));
        CHECK(seq_expect(3u, 130u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 120u, 20));
        CHECK(seq_expect(4u, 130u, TASK_ID_ALGORITHM, LOG_EVT_MISS, 0u, 120u, 15));
        CHECK(seq_expect(5u, 130u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 120u, 10));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->jobs[1].state == JOB_STATE_DROPPED);
        CHECK(impl->jobs[2].state == JOB_STATE_DROPPED);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 130u, 3u, 0u, 3u, 0u, 3u, 0u, 9u, 6u, 150u, 0u);
        scheduler_destroy(s);
    }
}

static void test_common_ready_slice_boundary(sched_policy_t policy)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* C-23: READY slice then pick (Q-10 option B), START carries exec_ms=5. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(seq_count == 1u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        check_state(s, 100u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
        CHECK(impl->jobs[0].state == JOB_STATE_RUNNING);
        CHECK(impl->jobs[0].executed_ms == 5u);
        CHECK(impl->context_switches == 0u && impl->last_running_task == -1);
        CHECK(seq_count == 1u);
        check_state(s, 105u, 1u, 0u, 0u, 0u, 0u, 0u, 1u, 1u, 100u, 1u);
        CHECK(ops->pick_next(s, 106u) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(1u, 106u, TASK_ID_SENSOR, LOG_EVT_START, 5u, 200u, 15));
        CHECK(impl->context_switches == 1u);
        CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
        check_state(s, 106u, 1u, 0u, 0u, 0u, 0u, 1u, 1u, 1u, 100u, 1u);
        CHECK(ops->pick_next(s, 107u) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 2u && impl->context_switches == 1u);
        CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
        ops->on_job_complete(s, TASK_ID_SENSOR, 108u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(2u, 108u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 5u, 200u, 15));
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        CHECK(impl->last_running_task == -1);
        check_state(s, 108u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
        CHECK(ops->pick_next(s, 109u) == -1);
        CHECK(seq_count == 3u && impl->context_switches == 1u);
        CHECK(impl->last_running_task == -1);
        check_state(s, 109u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-24(a): READY slice exactly reaches budget -> OVERRUN, no START. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 21u, 105u);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 105u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 21u, 200u, 0));
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        CHECK(impl->context_switches == 0u && impl->last_running_task == -1);
        check_state(s, 105u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 2u, 50u, 0u);
        CHECK(ops->pick_next(s, 106u) == -1);
        CHECK(seq_count == 2u && impl->context_switches == 0u);
        CHECK(impl->last_running_task == -1);
        check_state(s, 106u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-24(a) over variant: slice_ms=25 -> OVERRUN exec_ms=25. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 25u, 105u);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 105u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 25u, 200u, 0));
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        CHECK(impl->context_switches == 0u && impl->last_running_task == -1);
        check_state(s, 105u, 1u, 0u, 1u, 1u, 0u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-24(b): READY slice then expiry on pick_next -> MISS, no START. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
        CHECK(seq_count == 1u && impl->context_switches == 0u);
        CHECK(ops->pick_next(s, 200u) == -1);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 5u, 200u, 15));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->heap_size == 0u && impl->context_switches == 0u);
        CHECK(impl->last_running_task == -1);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-24(b) alternate: expiry via on_job_complete(now>=deadline). */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 200u);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 5u, 200u, 15));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->heap_size == 0u && impl->context_switches == 0u);
        CHECK(impl->last_running_task == -1);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* C-24(c): READY slice then direct completion -> COMPLETE, no START. */
    s = make_scheduler(policy, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 108u);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 108u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 5u, 200u, 15));
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        CHECK(impl->context_switches == 0u && impl->last_running_task == -1);
        check_state(s, 108u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 2u, 50u, 0u);
        CHECK(ops->pick_next(s, 109u) == -1);
        CHECK(seq_count == 2u && impl->context_switches == 0u);
        CHECK(impl->last_running_task == -1);
        check_state(s, 109u, 1u, 1u, 0u, 0u, 0u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }
}

/* ---- M2-1B S3 T-FIFO dedicated tests (F-01..F-07) ---- */
static void test_fifo_dedicated(void)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* F-01: three jobs released at the same time complete in FIFO order. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_release(s, TASK_ID_ALGORITHM, 100u);
        ops->on_release(s, TASK_ID_MONITOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_job_complete(s, TASK_ID_SENSOR, 101u);
        CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_ALGORITHM);
        ops->on_job_complete(s, TASK_ID_ALGORITHM, 102u);
        CHECK(ops->pick_next(s, 102u) == (int)TASK_ID_MONITOR);
        ops->on_job_complete(s, TASK_ID_MONITOR, 103u);
        CHECK(seq_count == 9u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
        CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
        CHECK(seq_expect(3u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(4u, 101u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
        CHECK(seq_expect(5u, 101u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
        CHECK(seq_expect(6u, 102u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 200u, 15));
        CHECK(seq_expect(7u, 102u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
        CHECK(seq_expect(8u, 103u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 1100u, 10));
        check_state(s, 103u, 3u, 3u, 0u, 0u, 0u, 3u, 9u, 6u, 150u, 0u);
        CHECK(impl->last_running_task == -1);
        CHECK(ops->pick_next(s, 103u) == -1);
        CHECK(seq_count == 9u && impl->context_switches == 3u);
        scheduler_destroy(s);
    }

    /* F-02: alternating release/complete across windows; sampling 1,0,1,2,1,0. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_job_complete(s, TASK_ID_SENSOR, 110u);
        ops->on_release(s, TASK_ID_ALGORITHM, 200u);
        ops->on_release(s, TASK_ID_MONITOR, 200u);
        CHECK(ops->pick_next(s, 200u) == (int)TASK_ID_ALGORITHM);
        ops->on_job_complete(s, TASK_ID_ALGORITHM, 210u);
        CHECK(ops->pick_next(s, 210u) == (int)TASK_ID_MONITOR);
        ops->on_job_complete(s, TASK_ID_MONITOR, 220u);
        CHECK(seq_count == 9u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
        CHECK(seq_expect(3u, 200u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 300u, 15));
        CHECK(seq_expect(4u, 200u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1200u, 10));
        CHECK(seq_expect(5u, 200u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 300u, 15));
        CHECK(seq_expect(6u, 210u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 300u, 15));
        CHECK(seq_expect(7u, 210u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1200u, 10));
        CHECK(seq_expect(8u, 220u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 1200u, 10));
        check_state(s, 220u, 3u, 3u, 0u, 0u, 0u, 3u, 5u, 6u, 83u, 0u);
        CHECK(impl->last_running_task == -1);
        scheduler_destroy(s);
    }

    /* F-03: cross-time release order and idempotent repeated pick_next. */
    {
        static const ads_task_param_t long_tasks[2] = {
            {TASK_ID_SENSOR, 200u, 200u, 20u, 24, CRIT_HIGH},
            {TASK_ID_MONITOR, 1000u, 1000u, 10u, 8, CRIT_LOW}
        };
        s = make_scheduler(SCHED_FIFO, long_tasks, 2, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 200u);
            CHECK(ops->pick_next(s, 200u) == (int)TASK_ID_SENSOR);
            CHECK(ops->pick_next(s, 205u) == (int)TASK_ID_SENSOR);
            CHECK(seq_count == 3u && impl->context_switches == 1u);
            ops->on_job_complete(s, TASK_ID_SENSOR, 210u);
            CHECK(ops->pick_next(s, 210u) == (int)TASK_ID_MONITOR);
            CHECK(seq_count == 5u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 300u, 20));
            CHECK(seq_expect(1u, 200u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1200u, 10));
            CHECK(seq_expect(2u, 200u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 300u, 20));
            CHECK(seq_expect(3u, 210u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 300u, 20));
            CHECK(seq_expect(4u, 210u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1200u, 10));
            check_state(s, 210u, 2u, 1u, 0u, 0u, 0u, 2u, 4u, 3u, 133u, 1u);
            CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
            scheduler_destroy(s);
        }
    }

    /* F-04: expiry cleanup plus a surviving candidate; sampling 1,2,1. */
    {
        static const ads_task_param_t expire_tasks[2] = {
            {TASK_ID_SENSOR, 100u, 10u, 5u, 24, CRIT_HIGH},
            {TASK_ID_MONITOR, 1000u, 1000u, 10u, 8, CRIT_LOW}
        };
        s = make_scheduler(SCHED_FIFO, expire_tasks, 2, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_MONITOR);
            CHECK(seq_count == 4u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 110u, 5));
            CHECK(seq_expect(1u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
            CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 110u, 5));
            CHECK(seq_expect(3u, 110u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
            check_state(s, 110u, 2u, 0u, 1u, 0u, 1u, 1u, 4u, 3u, 133u, 1u);
            CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
            scheduler_destroy(s);
        }
    }

    /* F-05 scenario 1: overwrite a READY job; sampling 1,1 -> 2/2/100. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_release(s, TASK_ID_SENSOR, 120u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 120u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 220u, 20));
        CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->last_running_task == -1);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 0u, 2u, 2u, 100u, 1u);
        scheduler_destroy(s);
    }

    /* F-05 scenario 2: overwrite a RUNNING job; no PREEMPT, sampling 1,1. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_release(s, TASK_ID_SENSOR, 120u);
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->last_running_task == -1);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 1u, 2u, 2u, 100u, 1u);
        CHECK(ops->pick_next(s, 120u) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 5u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 220u, 20));
        CHECK(seq_expect(3u, 120u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(seq_expect(4u, 120u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 220u, 20));
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 2u, 2u, 2u, 100u, 1u);
        CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
        scheduler_destroy(s);
    }

    /* F-06: non-monotonic release_ms constructs a FIFO logical PREEMPT.
     * Dedicated boundary acceptance only (Q-07/Q-09, plan section 4.4);
     * it does not describe the normal monotonic driver. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_release(s, TASK_ID_ALGORITHM, 50u);
        CHECK(ops->pick_next(s, 50u) == (int)TASK_ID_ALGORITHM);
        CHECK(seq_count == 5u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 50u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 150u, 15));
        CHECK(seq_expect(3u, 50u, TASK_ID_SENSOR, LOG_EVT_PREEMPT, 0u, 200u, 20));
        CHECK(seq_expect(4u, 50u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 150u, 15));
        CHECK(impl->jobs[0].state == JOB_STATE_RUNNING);
        CHECK(impl->heap_size == 2u);
        CHECK(impl->last_running_task == (int)TASK_ID_ALGORITHM);
        check_state(s, 50u, 2u, 0u, 0u, 0u, 0u, 2u, 3u, 2u, 150u, 2u);
        scheduler_destroy(s);
    }

    /* F-07 (COMPLETE): terminal A leaves the heap, then B is selected. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_release(s, TASK_ID_ALGORITHM, 100u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        CHECK(impl->last_running_task == -1);
        CHECK(ops->pick_next(s, 105u) == (int)TASK_ID_ALGORITHM);
        CHECK(seq_count == 5u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
        CHECK(seq_expect(3u, 105u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
        CHECK(seq_expect(4u, 105u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
        check_state(s, 105u, 2u, 1u, 0u, 0u, 0u, 2u, 4u, 3u, 133u, 1u);
        CHECK(impl->last_running_task == (int)TASK_ID_ALGORITHM);
        scheduler_destroy(s);
    }

    /* F-07 (expiry cleanup): A expires on pick_next, then B is selected. */
    {
        static const ads_task_param_t expire_tasks[2] = {
            {TASK_ID_SENSOR, 100u, 10u, 5u, 24, CRIT_HIGH},
            {TASK_ID_MONITOR, 1000u, 1000u, 10u, 8, CRIT_LOW}
        };
        s = make_scheduler(SCHED_FIFO, expire_tasks, 2, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_MONITOR);
            CHECK(seq_count == 5u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 110u, 5));
            CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 110u, 5));
            CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
            CHECK(seq_expect(3u, 110u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 110u, 5));
            CHECK(seq_expect(4u, 110u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
            CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
            CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
            check_state(s, 110u, 2u, 0u, 1u, 0u, 1u, 2u, 4u, 3u, 133u, 1u);
            scheduler_destroy(s);
        }
    }

    /* F-07 (OVERRUN): A overruns, leaves the heap, then B is selected. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_release(s, TASK_ID_ALGORITHM, 100u);
        ops->on_slice_end(s, TASK_ID_SENSOR, 21u, 105u);
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        CHECK(impl->last_running_task == -1);
        CHECK(ops->pick_next(s, 105u) == (int)TASK_ID_ALGORITHM);
        CHECK(seq_count == 5u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
        CHECK(seq_expect(3u, 105u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 21u, 200u, 0));
        CHECK(seq_expect(4u, 105u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
        check_state(s, 105u, 2u, 0u, 1u, 1u, 0u, 2u, 4u, 3u, 133u, 1u);
        CHECK(impl->last_running_task == (int)TASK_ID_ALGORITHM);
        scheduler_destroy(s);
    }
}

/* ---- M2-1B S3 T-FP dedicated tests (P-01..P-06) ---- */
static void test_fp_dedicated(void)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* P-01: highest priority first; completion order H -> M -> L. */
    s = make_scheduler(SCHED_FIXED_PRIO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_MONITOR, 100u);
        ops->on_release(s, TASK_ID_ALGORITHM, 100u);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_job_complete(s, TASK_ID_SENSOR, 101u);
        CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_ALGORITHM);
        ops->on_job_complete(s, TASK_ID_ALGORITHM, 102u);
        CHECK(ops->pick_next(s, 102u) == (int)TASK_ID_MONITOR);
        ops->on_job_complete(s, TASK_ID_MONITOR, 103u);
        CHECK(seq_count == 9u);
        CHECK(seq_expect(0u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
        CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
        CHECK(seq_expect(2u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(3u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(4u, 101u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
        CHECK(seq_expect(5u, 101u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
        CHECK(seq_expect(6u, 102u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 200u, 15));
        CHECK(seq_expect(7u, 102u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
        CHECK(seq_expect(8u, 103u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 1100u, 10));
        check_state(s, 103u, 3u, 3u, 0u, 0u, 0u, 3u, 9u, 6u, 150u, 0u);
        CHECK(impl->last_running_task == -1);
        CHECK(ops->pick_next(s, 103u) == -1);
        CHECK(seq_count == 9u && impl->context_switches == 3u);
        scheduler_destroy(s);
    }

    /* P-02 (a): equal priority tie-break by release_ms then job_id. */
    {
        static const ads_task_param_t equal_tasks[3] = {
            {TASK_ID_SENSOR, 200u, 200u, 20u, 10, CRIT_HIGH},
            {TASK_ID_ALGORITHM, 200u, 200u, 15u, 10, CRIT_MID},
            {TASK_ID_MONITOR, 200u, 200u, 10u, 10, CRIT_LOW}
        };
        s = make_scheduler(SCHED_FIXED_PRIO, equal_tasks, 3, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_ALGORITHM, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(s, TASK_ID_SENSOR, 101u);
            CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_ALGORITHM);
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 102u);
            CHECK(ops->pick_next(s, 102u) == (int)TASK_ID_MONITOR);
            ops->on_job_complete(s, TASK_ID_MONITOR, 103u);
            CHECK(seq_count == 9u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 300u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 300u, 15));
            CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 300u, 10));
            CHECK(seq_expect(3u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 300u, 20));
            CHECK(seq_expect(4u, 101u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 300u, 20));
            CHECK(seq_expect(5u, 101u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 300u, 15));
            CHECK(seq_expect(6u, 102u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 300u, 15));
            CHECK(seq_expect(7u, 102u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 300u, 10));
            CHECK(seq_expect(8u, 103u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 300u, 10));
            check_state(s, 103u, 3u, 3u, 0u, 0u, 0u, 3u, 9u, 6u, 150u, 0u);
            scheduler_destroy(s);
        }

        /* P-02 (b): cross-time release keeps priority tie-break stable. */
        s = make_scheduler(SCHED_FIXED_PRIO, equal_tasks, 3, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(s, TASK_ID_SENSOR, 110u);
            ops->on_release(s, TASK_ID_ALGORITHM, 200u);
            ops->on_release(s, TASK_ID_MONITOR, 200u);
            CHECK(ops->pick_next(s, 200u) == (int)TASK_ID_ALGORITHM);
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 210u);
            CHECK(ops->pick_next(s, 210u) == (int)TASK_ID_MONITOR);
            ops->on_job_complete(s, TASK_ID_MONITOR, 220u);
            CHECK(seq_count == 9u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 300u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 300u, 20));
            CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 300u, 20));
            CHECK(seq_expect(3u, 200u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 400u, 15));
            CHECK(seq_expect(4u, 200u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 400u, 10));
            CHECK(seq_expect(5u, 200u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 400u, 15));
            CHECK(seq_expect(6u, 210u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 400u, 15));
            CHECK(seq_expect(7u, 210u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 400u, 10));
            CHECK(seq_expect(8u, 220u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 400u, 10));
            check_state(s, 220u, 3u, 3u, 0u, 0u, 0u, 3u, 5u, 6u, 83u, 0u);
            CHECK(impl->last_running_task == -1);
            scheduler_destroy(s);
        }
    }

    /* P-03: higher priority arrival logically preempts the running job. */
    s = make_scheduler(SCHED_FIXED_PRIO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_MONITOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_MONITOR);
        ops->on_release(s, TASK_ID_SENSOR, 110u);
        CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 5u);
        CHECK(seq_expect(0u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
        CHECK(seq_expect(1u, 100u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
        CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 210u, 20));
        CHECK(seq_expect(3u, 110u, TASK_ID_MONITOR, LOG_EVT_PREEMPT, 0u, 1100u, 10));
        CHECK(seq_expect(4u, 110u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 210u, 20));
        CHECK(impl->jobs[2].state == JOB_STATE_RUNNING);
        CHECK(impl->jobs[0].state == JOB_STATE_RUNNING);
        CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
        check_state(s, 110u, 2u, 0u, 0u, 0u, 0u, 2u, 3u, 2u, 150u, 2u);
        scheduler_destroy(s);
    }

    /* P-04: after the high-priority job completes the lower one is selected. */
    s = make_scheduler(SCHED_FIXED_PRIO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_MONITOR, 100u);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_job_complete(s, TASK_ID_SENSOR, 101u);
        CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_MONITOR);
        ops->on_job_complete(s, TASK_ID_MONITOR, 102u);
        CHECK(seq_count == 6u);
        CHECK(seq_expect(0u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(2u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(3u, 101u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
        CHECK(seq_expect(4u, 101u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
        CHECK(seq_expect(5u, 102u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 1100u, 10));
        check_state(s, 102u, 2u, 2u, 0u, 0u, 0u, 2u, 4u, 4u, 100u, 0u);
        CHECK(impl->last_running_task == -1);
        CHECK(ops->pick_next(s, 102u) == -1);
        scheduler_destroy(s);
    }

    /* P-05: equal priority plus higher-priority preemption, then restore A. */
    {
        static const ads_task_param_t ab_tasks[3] = {
            {TASK_ID_SENSOR, 200u, 200u, 20u, 10, CRIT_HIGH},
            {TASK_ID_ALGORITHM, 200u, 200u, 15u, 10, CRIT_MID},
            {TASK_ID_MONITOR, 200u, 200u, 10u, 20, CRIT_LOW}
        };
        s = make_scheduler(SCHED_FIXED_PRIO, ab_tasks, 3, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_ALGORITHM, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_release(s, TASK_ID_MONITOR, 105u);
            CHECK(ops->pick_next(s, 105u) == (int)TASK_ID_MONITOR);
            ops->on_job_complete(s, TASK_ID_MONITOR, 110u);
            CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_SENSOR);
            CHECK(seq_count == 8u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 300u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 300u, 15));
            CHECK(seq_expect(2u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 300u, 20));
            CHECK(seq_expect(3u, 105u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 305u, 10));
            CHECK(seq_expect(4u, 105u, TASK_ID_SENSOR, LOG_EVT_PREEMPT, 0u, 300u, 20));
            CHECK(seq_expect(5u, 105u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 305u, 10));
            CHECK(seq_expect(6u, 110u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 305u, 10));
            CHECK(seq_expect(7u, 110u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 300u, 20));
            CHECK(impl->jobs[0].state == JOB_STATE_RUNNING);
            CHECK(impl->jobs[1].state == JOB_STATE_READY);
            CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
            check_state(s, 110u, 3u, 1u, 0u, 0u, 0u, 3u, 8u, 4u, 200u, 2u);
            scheduler_destroy(s);
        }
    }

    /* P-06 (1): overwrite READY; sampling 1,1 -> 2/2/100. */
    s = make_scheduler(SCHED_FIXED_PRIO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_release(s, TASK_ID_SENSOR, 120u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 120u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 220u, 20));
        CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->last_running_task == -1);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 0u, 2u, 2u, 100u, 1u);
        scheduler_destroy(s);
    }

    /* P-06 (2): overwrite RUNNING; no PREEMPT, sampling 1,1 -> 2/2/100. */
    s = make_scheduler(SCHED_FIXED_PRIO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_release(s, TASK_ID_SENSOR, 120u);
        CHECK(seq_count == 4u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 220u, 20));
        CHECK(seq_expect(3u, 120u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->last_running_task == -1);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 1u, 2u, 2u, 100u, 1u);
        scheduler_destroy(s);
    }

    /* P-06 (3): single expired job; sampling 1,0 -> 1/2/50. */
    s = make_scheduler(SCHED_FIXED_PRIO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 200u) == -1);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->last_running_task == -1);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* P-06 (4): expiry cleanup plus surviving candidate; sampling 1,2,1. */
    {
        static const ads_task_param_t expire_tasks[2] = {
            {TASK_ID_SENSOR, 100u, 10u, 5u, 24, CRIT_HIGH},
            {TASK_ID_MONITOR, 1000u, 1000u, 10u, 8, CRIT_LOW}
        };
        s = make_scheduler(SCHED_FIXED_PRIO, expire_tasks, 2, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_MONITOR);
            CHECK(seq_count == 4u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 110u, 5));
            CHECK(seq_expect(1u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
            CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 110u, 5));
            CHECK(seq_expect(3u, 110u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
            check_state(s, 110u, 2u, 0u, 1u, 0u, 1u, 1u, 4u, 3u, 133u, 1u);
            CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
            scheduler_destroy(s);
        }
    }

    /* P-06 (5): single OVERRUN; sampling 1,0 -> 1/2/50. */
    s = make_scheduler(SCHED_FIXED_PRIO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 21u, 105u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 21u, 200u, 0));
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        CHECK(impl->last_running_task == -1);
        check_state(s, 105u, 1u, 0u, 1u, 1u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* P-06 (6): single COMPLETE; sampling 1,0 -> 1/2/50. */
    s = make_scheduler(SCHED_FIXED_PRIO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        CHECK(impl->last_running_task == -1);
        check_state(s, 105u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }
}

/* ---- M2-1B S3 T-EDF dedicated tests (E-01..E-08) ---- */
static void test_edf_dedicated(void)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    /* E-01: deadline order B < A < C; completion B -> A -> C. */
    {
        static const ads_task_param_t order_tasks[3] = {
            {TASK_ID_SENSOR, 200u, 150u, 20u, 10, CRIT_MID},
            {TASK_ID_ALGORITHM, 200u, 100u, 15u, 10, CRIT_MID},
            {TASK_ID_MONITOR, 200u, 200u, 10u, 10, CRIT_MID}
        };
        s = make_scheduler(SCHED_EDF, order_tasks, 3, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_ALGORITHM, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_ALGORITHM);
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 101u);
            CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(s, TASK_ID_SENSOR, 102u);
            CHECK(ops->pick_next(s, 102u) == (int)TASK_ID_MONITOR);
            ops->on_job_complete(s, TASK_ID_MONITOR, 103u);
            CHECK(seq_count == 9u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 250u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
            CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 300u, 10));
            CHECK(seq_expect(3u, 100u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
            CHECK(seq_expect(4u, 101u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 200u, 15));
            CHECK(seq_expect(5u, 101u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 250u, 20));
            CHECK(seq_expect(6u, 102u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 250u, 20));
            CHECK(seq_expect(7u, 102u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 300u, 10));
            CHECK(seq_expect(8u, 103u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 300u, 10));
            check_state(s, 103u, 3u, 3u, 0u, 0u, 0u, 3u, 9u, 6u, 150u, 0u);
            CHECK(impl->last_running_task == -1);
            CHECK(ops->pick_next(s, 103u) == -1);
            CHECK(seq_count == 9u && impl->context_switches == 3u);
            scheduler_destroy(s);
        }
    }

    /* E-02: earlier absolute deadline preempts the running job. */
    {
        static const ads_task_param_t preempt_tasks[2] = {
            {TASK_ID_SENSOR, 200u, 100u, 20u, 10, CRIT_MID},
            {TASK_ID_ALGORITHM, 200u, 50u, 15u, 10, CRIT_MID}
        };
        s = make_scheduler(SCHED_EDF, preempt_tasks, 2, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_release(s, TASK_ID_ALGORITHM, 110u);
            CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_ALGORITHM);
            CHECK(seq_count == 5u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
            CHECK(seq_expect(2u, 110u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 160u, 15));
            CHECK(seq_expect(3u, 110u, TASK_ID_SENSOR, LOG_EVT_PREEMPT, 0u, 200u, 20));
            CHECK(seq_expect(4u, 110u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 160u, 15));
            check_state(s, 110u, 2u, 0u, 0u, 0u, 0u, 2u, 3u, 2u, 150u, 2u);
            CHECK(impl->jobs[0].state == JOB_STATE_RUNNING);
            CHECK(impl->last_running_task == (int)TASK_ID_ALGORITHM);
            scheduler_destroy(s);
        }
    }

    /* E-03: same deadline -> criticality HIGH > MID > LOW. */
    {
        static const ads_task_param_t crit_tasks[3] = {
            {TASK_ID_SENSOR, 100u, 100u, 20u, 10, CRIT_LOW},
            {TASK_ID_ALGORITHM, 100u, 100u, 15u, 10, CRIT_MID},
            {TASK_ID_MONITOR, 100u, 100u, 10u, 10, CRIT_HIGH}
        };
        s = make_scheduler(SCHED_EDF, crit_tasks, 3, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_ALGORITHM, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_MONITOR);
            ops->on_job_complete(s, TASK_ID_MONITOR, 101u);
            CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_ALGORITHM);
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 102u);
            CHECK(ops->pick_next(s, 102u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(s, TASK_ID_SENSOR, 103u);
            CHECK(seq_count == 9u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
            CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 200u, 10));
            CHECK(seq_expect(3u, 100u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 200u, 10));
            CHECK(seq_expect(4u, 101u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 200u, 10));
            CHECK(seq_expect(5u, 101u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
            CHECK(seq_expect(6u, 102u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 200u, 15));
            CHECK(seq_expect(7u, 102u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
            CHECK(seq_expect(8u, 103u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
            check_state(s, 103u, 3u, 3u, 0u, 0u, 0u, 3u, 9u, 6u, 150u, 0u);
            scheduler_destroy(s);
        }
    }

    /* E-04: same deadline and criticality -> priority 30 > 20 > 10. */
    {
        static const ads_task_param_t prio_tasks[3] = {
            {TASK_ID_SENSOR, 100u, 100u, 20u, 30, CRIT_MID},
            {TASK_ID_ALGORITHM, 100u, 100u, 15u, 20, CRIT_MID},
            {TASK_ID_MONITOR, 100u, 100u, 10u, 10, CRIT_MID}
        };
        s = make_scheduler(SCHED_EDF, prio_tasks, 3, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_ALGORITHM, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(s, TASK_ID_SENSOR, 101u);
            CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_ALGORITHM);
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 102u);
            CHECK(ops->pick_next(s, 102u) == (int)TASK_ID_MONITOR);
            ops->on_job_complete(s, TASK_ID_MONITOR, 103u);
            CHECK(seq_count == 9u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
            CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 200u, 10));
            CHECK(seq_expect(3u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
            CHECK(seq_expect(4u, 101u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
            CHECK(seq_expect(5u, 101u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
            CHECK(seq_expect(6u, 102u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 200u, 15));
            CHECK(seq_expect(7u, 102u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 200u, 10));
            CHECK(seq_expect(8u, 103u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 200u, 10));
            check_state(s, 103u, 3u, 3u, 0u, 0u, 0u, 3u, 9u, 6u, 150u, 0u);
            scheduler_destroy(s);
        }
    }

    /* E-05: cross-window deadlines; 10+D_A < 20+D_B keeps A first. */
    {
        static const ads_task_param_t cross_tasks[2] = {
            {TASK_ID_SENSOR, 100u, 20u, 20u, 10, CRIT_MID},
            {TASK_ID_ALGORITHM, 100u, 20u, 15u, 10, CRIT_MID}
        };
        s = make_scheduler(SCHED_EDF, cross_tasks, 2, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 10u);
            ops->on_release(s, TASK_ID_ALGORITHM, 20u);
            CHECK(ops->pick_next(s, 20u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(s, TASK_ID_SENSOR, 25u);
            CHECK(ops->pick_next(s, 25u) == (int)TASK_ID_ALGORITHM);
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 30u);
            CHECK(seq_count == 6u);
            CHECK(seq_expect(0u, 10u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 30u, 20));
            CHECK(seq_expect(1u, 20u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 40u, 15));
            CHECK(seq_expect(2u, 20u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 30u, 20));
            CHECK(seq_expect(3u, 25u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 30u, 20));
            CHECK(seq_expect(4u, 25u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 40u, 15));
            CHECK(seq_expect(5u, 30u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 40u, 15));
            check_state(s, 30u, 2u, 2u, 0u, 0u, 0u, 2u, 4u, 4u, 100u, 0u);
            CHECK(impl->last_running_task == -1);
            scheduler_destroy(s);
        }
    }

    /* E-06: same-time release with ascending deadlines completes in order. */
    {
        static const ads_task_param_t plain_tasks[3] = {
            {TASK_ID_SENSOR, 300u, 100u, 20u, 10, CRIT_MID},
            {TASK_ID_ALGORITHM, 300u, 150u, 15u, 10, CRIT_MID},
            {TASK_ID_MONITOR, 300u, 200u, 10u, 10, CRIT_MID}
        };
        s = make_scheduler(SCHED_EDF, plain_tasks, 3, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_ALGORITHM, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(s, TASK_ID_SENSOR, 101u);
            CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_ALGORITHM);
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 102u);
            CHECK(ops->pick_next(s, 102u) == (int)TASK_ID_MONITOR);
            ops->on_job_complete(s, TASK_ID_MONITOR, 103u);
            CHECK(seq_count == 9u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 250u, 15));
            CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 300u, 10));
            CHECK(seq_expect(3u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
            CHECK(seq_expect(4u, 101u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
            CHECK(seq_expect(5u, 101u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 250u, 15));
            CHECK(seq_expect(6u, 102u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 250u, 15));
            CHECK(seq_expect(7u, 102u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 300u, 10));
            CHECK(seq_expect(8u, 103u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 300u, 10));
            check_state(s, 103u, 3u, 3u, 0u, 0u, 0u, 3u, 9u, 6u, 150u, 0u);
            scheduler_destroy(s);
        }
    }

    /* E-07: fully equal keys -> earlier release/job_id wins; sampling 1,2,1,0. */
    {
        static const ads_task_param_t equal_tasks[2] = {
            {TASK_ID_SENSOR, 100u, 100u, 20u, 10, CRIT_MID},
            {TASK_ID_ALGORITHM, 100u, 100u, 15u, 10, CRIT_MID}
        };
        s = make_scheduler(SCHED_EDF, equal_tasks, 2, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_ALGORITHM, 100u);
            CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
            CHECK(ops->pick_next(s, 105u) == (int)TASK_ID_ALGORITHM);
            ops->on_job_complete(s, TASK_ID_ALGORITHM, 110u);
            CHECK(seq_count == 6u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
            CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
            CHECK(seq_expect(2u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
            CHECK(seq_expect(3u, 105u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
            CHECK(seq_expect(4u, 105u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
            CHECK(seq_expect(5u, 110u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u, 200u, 15));
            check_state(s, 110u, 2u, 2u, 0u, 0u, 0u, 2u, 4u, 4u, 100u, 0u);
            CHECK(impl->last_running_task == -1);
            scheduler_destroy(s);
        }
    }

    /* E-08 (1): EDF overwrite READY; sampling 1,1 -> 2/2/100. */
    s = make_scheduler(SCHED_EDF, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        ops->on_release(s, TASK_ID_SENSOR, 120u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 120u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 220u, 20));
        CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->last_running_task == -1);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 0u, 2u, 2u, 100u, 1u);
        scheduler_destroy(s);
    }

    /* E-08 (2): EDF overwrite RUNNING; no PREEMPT, sampling 1,1 -> 2/2/100. */
    s = make_scheduler(SCHED_EDF, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_release(s, TASK_ID_SENSOR, 120u);
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->last_running_task == -1);
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 1u, 2u, 2u, 100u, 1u);
        CHECK(ops->pick_next(s, 120u) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 5u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 220u, 20));
        CHECK(seq_expect(3u, 120u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(seq_expect(4u, 120u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 220u, 20));
        check_state(s, 120u, 2u, 0u, 1u, 0u, 1u, 2u, 2u, 2u, 100u, 1u);
        scheduler_destroy(s);
    }

    /* E-08 (3): EDF expiry cleanup single job; sampling 1,0 -> 1/2/50. */
    s = make_scheduler(SCHED_EDF, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 200u) == -1);
        CHECK(seq_count == 2u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 200u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 0u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* E-08 (4): EDF expiry cleanup with surviving candidate; sampling 1,2,1. */
    {
        static const ads_task_param_t expire_tasks[2] = {
            {TASK_ID_SENSOR, 100u, 10u, 5u, 24, CRIT_HIGH},
            {TASK_ID_MONITOR, 1000u, 1000u, 10u, 8, CRIT_LOW}
        };
        s = make_scheduler(SCHED_EDF, expire_tasks, 2, NULL);
        CHECK(s != NULL);
        if (s != NULL) {
            ops = scheduler_get_ops(s);
            impl = sched_impl_from_public(s);
            ops->on_release(s, TASK_ID_SENSOR, 100u);
            ops->on_release(s, TASK_ID_MONITOR, 100u);
            CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_MONITOR);
            CHECK(seq_count == 4u);
            CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 110u, 5));
            CHECK(seq_expect(1u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1100u, 10));
            CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 110u, 5));
            CHECK(seq_expect(3u, 110u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1100u, 10));
            check_state(s, 110u, 2u, 0u, 1u, 0u, 1u, 1u, 4u, 3u, 133u, 1u);
            CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
            scheduler_destroy(s);
        }
    }

    /* E-08 (5): EDF single OVERRUN; sampling 1,0 -> 1/2/50. */
    s = make_scheduler(SCHED_EDF, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 21u, 105u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 21u, 200u, 0));
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        CHECK(impl->last_running_task == -1);
        check_state(s, 105u, 1u, 0u, 1u, 1u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }

    /* E-08 (6): EDF single COMPLETE + idempotent / empty pick (no sampling). */
    s = make_scheduler(SCHED_EDF, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 100u);
        CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
        CHECK(ops->pick_next(s, 101u) == (int)TASK_ID_SENSOR);
        CHECK(seq_count == 2u && impl->context_switches == 1u);
        ops->on_job_complete(s, TASK_ID_SENSOR, 105u);
        CHECK(seq_count == 3u);
        CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 200u, 20));
        CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
        CHECK(seq_expect(2u, 105u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 200u, 20));
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        CHECK(impl->last_running_task == -1);
        check_state(s, 105u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
        CHECK(ops->pick_next(s, 106u) == -1);
        CHECK(seq_count == 3u);
        check_state(s, 106u, 1u, 1u, 0u, 0u, 0u, 1u, 1u, 2u, 50u, 0u);
        scheduler_destroy(s);
    }
}

/* ---- M2-1C ADS policy tests ---- */
static load_stats_t ads_stats(uint32_t now_ms, uint32_t utilization_pm,
                              uint32_t miss_rate_pm, uint32_t ready_q_len)
{
    load_stats_t st;
    memset(&st, 0, sizeof(st));
    st.now_ms = now_ms;
    st.utilization_pm = utilization_pm;
    st.miss_rate_pm = miss_rate_pm;
    st.ready_q_len = ready_q_len;
    return st;
}

static int ads_event_equal(const exec_log_t *a, const exec_log_t *b)
{
    return a->time_ms == b->time_ms && a->task_id == b->task_id &&
           a->event == b->event && a->exec_ms == b->exec_ms &&
           a->deadline_ms == b->deadline_ms &&
           a->budget_left == b->budget_left;
}

static void test_ads_overload_compress(void)
{
    static const ads_task_param_t over_tasks[4] = {
        {TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH},
        {TASK_ID_ALGORITHM, 100u, 100u, 15u, 20, CRIT_MID},
        {TASK_ID_GIMBAL, 1000u, 1000u, 500u, 10, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 400u, 5, CRIT_LOW}
    };
    static const ads_task_param_t stop_tasks[4] = {
        {TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH},
        {TASK_ID_GIMBAL, 1000u, 1000u, 700u, 1, CRIT_LOW},
        {TASK_ID_OLED, 1000u, 1000u, 100u, 2, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 100u, 5, CRIT_LOW}
    };
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    ads_task_param_t eff;
    load_stats_t st;

    /* U=1250 -> compress LOW by priority ascending: MONITOR (prio 5) first,
       then GIMBAL (prio 10); stop once U <= 1000. */
    s = make_scheduler(SCHED_ADS, over_tasks, 4, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }
    CHECK(scheduler_collect_stats(s, 100u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1250u);
    ops->on_feedback(s, &st);

    CHECK(scheduler_get_effective_param(s, TASK_ID_SENSOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 20u && eff.period_ms == 100u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_ALGORITHM, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 15u && eff.period_ms == 100u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 280u && eff.period_ms == 1500u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 350u && eff.period_ms == 1500u);
    CHECK(impl->suppressed[0] == 0 && impl->suppressed[1] == 0);
    CHECK(impl->suppressed[2] == 1 && impl->suppressed[3] == 1);
    CHECK(impl->ads_recover_count == 0 && impl->ads_in_recovery == 0);
    CHECK(scheduler_collect_stats(s, 100u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 769u);

    /* Suppressed LOW admission rejected with RELEASE -> MISS for same job. */
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 200u);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(0u, 200u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1200u, 280));
    CHECK(seq_expect(1u, 200u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1200u, 280));
    CHECK(impl->jobs[3].state == JOB_STATE_DROPPED);
    CHECK(impl->heap_size == 0u);
    check_state(s, 200u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u);

    /* HIGH is admitted normally while LOW suppression is active. */
    ops->on_release(s, TASK_ID_SENSOR, 210u);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(2u, 210u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 310u, 20));
    CHECK(impl->jobs[0].state == JOB_STATE_READY);
    check_state(s, 210u, 2u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 100u, 1u);
    scheduler_destroy(s);

    /* Stop before remaining LOW tasks: U=1100 -> GIMBAL (prio 1) compressed
       once to U=726 <= 1000; OLED/MONITOR stay initial but suppressed. */
    s = make_scheduler(SCHED_ADS, stop_tasks, 4, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }
    CHECK(scheduler_collect_stats(s, 50u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1100u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 490u && eff.period_ms == 1500u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_OLED, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 100u && eff.period_ms == 1000u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 100u && eff.period_ms == 1000u);
    CHECK(impl->suppressed[1] == 1 && impl->suppressed[2] == 1 &&
          impl->suppressed[3] == 1);
    CHECK(scheduler_collect_stats(s, 50u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 726u);
    scheduler_destroy(s);
}

static void test_ads_overload_other_triggers(void)
{
    scheduler_t *s = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    ads_task_param_t eff;
    load_stats_t st;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Low-load window (q == 8 is not > queue_th): count advances only. */
    st = ads_stats(5u, 360u, 0u, 8u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 0);
    CHECK(impl->suppressed[2] == 0);

    /* miss_rate_pm == 50 is not > miss_th_pm; also not low-load (20),
       so the counter resets and ADS stays untouched. */
    st = ads_stats(10u, 360u, 50u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 0);
    CHECK(impl->ads_recover_count == 0 && impl->ads_in_recovery == 0);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);

    /* miss_rate_pm > 50 with U <= 1000: suppress all LOW, no compression. */
    st = ads_stats(20u, 360u, 51u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1);
    CHECK(impl->suppressed[0] == 0 && impl->suppressed[1] == 0);
    CHECK(impl->ads_recover_count == 0 && impl->ads_in_recovery == 0);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    CHECK(scheduler_collect_stats(s, 20u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 360u);

    /* ready_q_len > 8 with U <= 1000: also suppression only. */
    st = ads_stats(30u, 360u, 0u, 9u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);

    /* stats == NULL resets only the window counters, not ADS state. */
    seq_reset();
    ops->on_release(s, TASK_ID_SENSOR, 40u);
    CHECK(seq_count == 1u);
    CHECK(impl->heap_size == 1u);
    CHECK(scheduler_collect_stats(s, 50u, &st) == OWL_OK);
    CHECK(st.total_jobs == 1u && st.ready_q_len == 1u);
    ops->on_feedback(s, NULL);
    CHECK(scheduler_collect_stats(s, 50u, &st) == OWL_OK);
    CHECK(st.total_jobs == 0u && st.ready_q_len == 1u);
    CHECK(impl->ready_q_samples == 0u);
    CHECK(impl->suppressed[2] == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    scheduler_destroy(s);
}

static void ads_edf_sequence(scheduler_t *s, const scheduler_ops_t *ops, int *picks)
{
    load_stats_t low = ads_stats(130u, 360u, 0u, 0u);
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    ops->on_release(s, TASK_ID_ALGORITHM, 110u);
    ops->on_release(s, TASK_ID_MONITOR, 120u);
    picks[0] = ops->pick_next(s, 120u);
    ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 125u);
    picks[1] = ops->pick_next(s, 125u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 130u);
    ops->on_feedback(s, &low);
    picks[2] = ops->pick_next(s, 130u);
    ops->on_slice_end(s, TASK_ID_ALGORITHM, 3u, 135u);
    ops->on_job_complete(s, TASK_ID_ALGORITHM, 140u);
    picks[3] = ops->pick_next(s, 140u);
    ops->on_job_complete(s, TASK_ID_MONITOR, 150u);
    picks[4] = ops->pick_next(s, 150u);
}

static void test_ads_edf_equivalence(void)
{
    scheduler_t *edf;
    scheduler_t *ads;
    const scheduler_ops_t *ops_edf;
    const scheduler_ops_t *ops_ads;
    exec_log_t saved[SEQ_CAPACITY];
    unsigned saved_count, i;
    int picks_edf[5];
    int picks_ads[5];
    load_stats_t st_edf, st_ads;
    ads_task_param_t eff_edf, eff_ads;

    edf = make_scheduler(SCHED_EDF, sample_tasks, 3, NULL);
    CHECK(edf != NULL);
    if (edf == NULL) return;
    ops_edf = scheduler_get_ops(edf);
    CHECK(ops_edf != NULL);
    if (ops_edf == NULL) { scheduler_destroy(edf); return; }
    ads_edf_sequence(edf, ops_edf, picks_edf);
    saved_count = seq_count;
    CHECK(saved_count == 9u);
    if (saved_count > SEQ_CAPACITY) saved_count = SEQ_CAPACITY;
    memcpy(saved, seq_log, saved_count * sizeof(saved[0]));
    CHECK(scheduler_collect_stats(edf, 150u, &st_edf) == OWL_OK);

    ads = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    CHECK(ads != NULL);
    if (ads == NULL) { scheduler_destroy(edf); return; }
    ops_ads = scheduler_get_ops(ads);
    CHECK(ops_ads != NULL);
    if (ops_ads == NULL) { scheduler_destroy(edf); scheduler_destroy(ads); return; }
    ads_edf_sequence(ads, ops_ads, picks_ads);

    for (i = 0u; i < 5u; ++i) CHECK(picks_edf[i] == picks_ads[i]);
    CHECK(picks_edf[0] == (int)TASK_ID_SENSOR);
    CHECK(picks_edf[1] == (int)TASK_ID_SENSOR);
    CHECK(picks_edf[2] == (int)TASK_ID_ALGORITHM);
    CHECK(picks_edf[3] == (int)TASK_ID_MONITOR);
    CHECK(picks_edf[4] == -1);
    CHECK(seq_count == saved_count);
    for (i = 0u; i < saved_count && i < seq_count; ++i)
        CHECK(ads_event_equal(&saved[i], &seq_log[i]));
    CHECK(scheduler_collect_stats(ads, 150u, &st_ads) == OWL_OK);
    CHECK(memcmp(&st_edf, &st_ads, sizeof(st_edf)) == 0);
    for (i = 0u; i < 3u; ++i) {
        CHECK(scheduler_get_effective_param(edf, sample_tasks[i].task_id,
                                            &eff_edf) == OWL_OK);
        CHECK(scheduler_get_effective_param(ads, sample_tasks[i].task_id,
                                            &eff_ads) == OWL_OK);
        CHECK(eff_edf.budget_ms == eff_ads.budget_ms &&
              eff_edf.period_ms == eff_ads.period_ms &&
              eff_edf.deadline_ms == eff_ads.deadline_ms);
    }
    scheduler_destroy(edf);
    scheduler_destroy(ads);
}

static void test_ads_reject_admission(void)
{
    scheduler_t *s = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Running LOW job; suppression begins; rejected overwrite release emits
       RELEASE(new) -> MISS(old) -> MISS(new) and resets last_running_task. */
    ops->on_release(s, TASK_ID_MONITOR, 10u);
    CHECK(ops->pick_next(s, 11u) == (int)TASK_ID_MONITOR);
    CHECK(impl->last_running_task == (int)TASK_ID_MONITOR);
    CHECK(impl->context_switches == 1u);
    st = ads_stats(20u, 360u, 60u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1);
    CHECK(impl->heap_size == 1u);
    CHECK(impl->jobs[2].state == JOB_STATE_RUNNING);

    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 30u);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(0u, 30u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1030u, 10));
    CHECK(seq_expect(1u, 30u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1010u, 10));
    CHECK(seq_expect(2u, 30u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1030u, 10));
    CHECK(impl->jobs[2].state == JOB_STATE_DROPPED);
    CHECK(impl->heap_size == 0u);
    CHECK(impl->last_running_task == -1);
    CHECK(impl->context_switches == 1u);
    check_state(s, 30u, 1u, 0u, 2u, 0u, 2u, 1u, 0u, 0u, 0u, 0u);

    /* Old READY job overwritten by rejected release: same event order;
       an in-heap LOW job is not dropped when suppression starts. */
    impl->suppressed[2] = 0u;
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 40u);
    CHECK(seq_count == 1u);
    CHECK(impl->jobs[2].state == JOB_STATE_READY);
    CHECK(impl->heap_size == 1u);
    impl->suppressed[2] = 1u;
    st = ads_stats(45u, 360u, 60u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->heap_size == 1u);
    CHECK(impl->jobs[2].state == JOB_STATE_READY);
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 50u);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(0u, 50u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1050u, 10));
    CHECK(seq_expect(1u, 50u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1040u, 10));
    CHECK(seq_expect(2u, 50u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1050u, 10));
    CHECK(impl->jobs[2].state == JOB_STATE_DROPPED);
    CHECK(impl->heap_size == 0u);
    CHECK(impl->last_running_task == -1);
    check_state(s, 50u, 1u, 0u, 2u, 0u, 2u, 1u, 0u, 0u, 0u, 0u);
    scheduler_destroy(s);

    /* Existing LOW job finishes normally; the next release is rejected. */
    s = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }
    ops->on_release(s, TASK_ID_MONITOR, 10u);
    CHECK(ops->pick_next(s, 10u) == (int)TASK_ID_MONITOR);
    st = ads_stats(20u, 360u, 60u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1);
    CHECK(ops->pick_next(s, 20u) == (int)TASK_ID_MONITOR);
    ops->on_slice_end(s, TASK_ID_MONITOR, 2u, 20u);
    CHECK(impl->jobs[2].executed_ms == 2u);
    ops->on_job_complete(s, TASK_ID_MONITOR, 21u);
    CHECK(impl->jobs[2].state == JOB_STATE_DONE);
    CHECK(impl->last_running_task == -1);
    CHECK(impl->heap_size == 0u);
    check_state(s, 21u, 0u, 1u, 0u, 0u, 0u, 1u, 0u, 1u, 0u, 0u);
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 30u);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(0u, 30u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1030u, 10));
    CHECK(seq_expect(1u, 30u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1030u, 10));
    CHECK(impl->jobs[2].state == JOB_STATE_DROPPED);
    scheduler_destroy(s);
}

static void test_ads_recover_hysteresis(void)
{
    static const ads_task_param_t rec_tasks[3] = {
        {TASK_ID_SENSOR, 100u, 100u, 10u, 24, CRIT_HIGH},
        {TASK_ID_GIMBAL, 1000u, 1000u, 450u, 10, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 500u, 5, CRIT_LOW}
    };
    scheduler_t *s = make_scheduler(SCHED_ADS, rec_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    ads_task_param_t eff;
    load_stats_t st, low;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* U=1050 -> MONITOR (prio 5) compresses to 350/1500, U=783; GIMBAL
       stays initial; both LOW suppressed. */
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1050u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 783u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 350u && eff.period_ms == 1500u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 450u && eff.period_ms == 1000u);
    CHECK(impl->suppressed[1] == 1 && impl->suppressed[2] == 1);
    CHECK(impl->ads_recover_count == 0 && impl->ads_in_recovery == 0);

    low = ads_stats(100u, 783u, 0u, 0u);
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 0);
    CHECK(impl->suppressed[1] == 1 && impl->suppressed[2] == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 350u && eff.period_ms == 1500u);
    low.now_ms = 200u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 2 && impl->ads_in_recovery == 0);
    CHECK(impl->suppressed[1] == 1 && impl->suppressed[2] == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 350u && eff.period_ms == 1500u);

    /* K-th low window enters recovery immediately and clears suppression. */
    low.now_ms = 300u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 3 && impl->ads_in_recovery == 1);
    CHECK(impl->suppressed[0] == 0 && impl->suppressed[1] == 0 &&
          impl->suppressed[2] == 0);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 385u && eff.period_ms == 1364u);

    /* One recovery step per following low window while U <= 1000. */
    low.now_ms = 400u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 3 && impl->ads_in_recovery == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 424u && eff.period_ms == 1240u);
    low.now_ms = 500u;
    ops->on_feedback(s, &low);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 467u && eff.period_ms == 1128u);

    /* Next candidate would push U to 1050 > 1000: not applied. */
    low.now_ms = 600u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 3 && impl->ads_in_recovery == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 467u && eff.period_ms == 1128u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 450u && eff.period_ms == 1000u);

    /* Non-low window (miss_rate_pm == 20 boundary) resets hysteresis. */
    st = ads_stats(650u, 783u, 20u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 0 && impl->ads_in_recovery == 0);
    CHECK(impl->suppressed[2] == 0);
    low.now_ms = 700u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 0);
    low.now_ms = 800u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 2 && impl->ads_in_recovery == 0);
    low.now_ms = 900u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 3 && impl->ads_in_recovery == 1);
    CHECK(impl->suppressed[2] == 0);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 467u && eff.period_ms == 1128u);

    /* Overload resets recovery state and re-suppresses; K low windows are
       required again. U <= 1000 so no new compression. */
    st = ads_stats(1000u, 783u, 60u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 0 && impl->ads_in_recovery == 0);
    CHECK(impl->suppressed[1] == 1 && impl->suppressed[2] == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 467u && eff.period_ms == 1128u);
    low.now_ms = 1100u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 0);
    CHECK(impl->suppressed[2] == 1);
    low.now_ms = 1200u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 2 && impl->ads_in_recovery == 0);
    CHECK(impl->suppressed[2] == 1);
    low.now_ms = 1300u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 3 && impl->ads_in_recovery == 1);
    CHECK(impl->suppressed[1] == 0 && impl->suppressed[2] == 0);
    /* Recovery is attempted again but the same candidate still exceeds U. */
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 467u && eff.period_ms == 1128u);
    scheduler_destroy(s);
}

static void test_ads_recover_bounds(void)
{
    static const ads_params_t cfg_step100 = {
        1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 1u, 100u, 0u, 0u
    };
    static const ads_params_t cfg_step200 = {
        1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 1u, 200u, 0u, 0u
    };
    scheduler_t *s;
    sched_impl_t *impl;
    const scheduler_ops_t *ops;
    ads_task_param_t eff;
    load_stats_t low;

    /* recover_step_pct == 100: at least +1 budget and -1 period per step. */
    s = make_scheduler(SCHED_ADS, sample_tasks, 3, &cfg_step100);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    impl->effective[2].budget_ms = 5u;
    impl->effective[2].period_ms = 1500u;
    impl->suppressed[2] = 1u;
    low = ads_stats(10u, 360u, 0u, 0u);
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 1);
    CHECK(impl->suppressed[2] == 0);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 6u && eff.period_ms == 1499u);
    low.now_ms = 20u;
    ops->on_feedback(s, &low);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 7u && eff.period_ms == 1498u);
    scheduler_destroy(s);

    /* recover_step_pct == 200: caps at initial (B0, P0); a restored task is
       skipped next window while global recovery flag persists until non-low. */
    s = make_scheduler(SCHED_ADS, sample_tasks, 3, &cfg_step200);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    impl->effective[2].budget_ms = 5u;
    impl->effective[2].period_ms = 2000u;
    impl->suppressed[2] = 1u;
    low = ads_stats(100u, 360u, 0u, 0u);
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 1);
    CHECK(impl->suppressed[2] == 0);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    CHECK(eff.budget_ms == impl->initial[2].budget_ms &&
          eff.period_ms == impl->initial[2].period_ms);
    low.now_ms = 200u;
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    scheduler_destroy(s);
}

static void test_ads_overflow_saturation(void)
{
    static const ads_task_param_t huge_tasks[2] = {
        {TASK_ID_SENSOR, UINT32_MAX, UINT32_MAX, UINT32_MAX, 24, CRIT_HIGH},
        {TASK_ID_MONITOR, UINT32_MAX, UINT32_MAX, UINT32_MAX, 8, CRIT_LOW}
    };
    static const ads_task_param_t floor_tasks[3] = {
        {TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH},
        {TASK_ID_GIMBAL, 1000u, 1000u, 520u, 10, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 400u, 5, CRIT_LOW}
    };
    static const ads_params_t cfg_floor = {
        1u, 200u, 1u, 100u, 50u, 800u, 20u, 8u, 3u, 110u, 5u, 1000u
    };
    static const ads_params_t cfg_beta_max = {
        1u, 200u, 100u, 65535u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 2000u
    };
    static const ads_params_t cfg_step_max = {
        1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 1u, 65535u, 0u, 0u
    };
    scheduler_t *s;
    sched_impl_t *impl;
    const scheduler_ops_t *ops;
    ads_task_param_t eff;
    load_stats_t st;

    /* UINT32_MAX task params: uint64 intermediates saturate, no wrap. */
    s = make_scheduler(SCHED_ADS, huge_tasks, 2, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    CHECK(scheduler_collect_stats(s, 0u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 2000u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[1] == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 3006477106u && eff.period_ms == UINT32_MAX);
    CHECK(scheduler_collect_stats(s, 1u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1699u);

    /* Deadline saturates; budget_left clamps at INT32_MAX in events. */
    seq_reset();
    ops->on_release(s, TASK_ID_SENSOR, UINT32_MAX - 5u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, UINT32_MAX - 5u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u,
                     UINT32_MAX, INT32_MAX));
    CHECK(impl->jobs[0].deadline_ms == UINT32_MAX);
    CHECK(impl->jobs[0].state == JOB_STATE_READY);
    ops->on_release(s, TASK_ID_MONITOR, 100u);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(1u, 100u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u,
                     UINT32_MAX, INT32_MAX));
    CHECK(seq_expect(2u, 100u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u,
                     UINT32_MAX, INT32_MAX));
    CHECK(impl->jobs[1].state == JOB_STATE_DROPPED);
    check_state(s, 100u, 2u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 100u, 1u);
    scheduler_destroy(s);

    /* alpha=1 floors to budget_min_ms=5; beta=100 keeps P and period_max
       clips it to 1000; U drops from 1120 to 725 and compression stops. */
    s = make_scheduler(SCHED_ADS, floor_tasks, 3, &cfg_floor);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1120u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 5u && eff.period_ms == 1000u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 520u && eff.period_ms == 1000u);
    CHECK(impl->suppressed[1] == 1 && impl->suppressed[2] == 1);
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 725u);
    scheduler_destroy(s);

    /* beta=65535 saturates at period_max_ms=2000 without wrap. */
    s = make_scheduler(SCHED_ADS, floor_tasks, 3, &cfg_beta_max);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    CHECK(scheduler_collect_stats(s, 20u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1120u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 400u && eff.period_ms == 2000u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 520u && eff.period_ms == 1000u);
    CHECK(scheduler_collect_stats(s, 20u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 920u);
    scheduler_destroy(s);

    /* recover_step_pct=65535 saturates back to initial (10, 1000). */
    s = make_scheduler(SCHED_ADS, sample_tasks, 3, &cfg_step_max);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    impl->effective[2].budget_ms = 5u;
    impl->effective[2].period_ms = 2000u;
    impl->suppressed[2] = 1u;
    st = ads_stats(30u, 360u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 0);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 1);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    scheduler_destroy(s);
}

static void test_ads_stats_sink(void)
{
    scheduler_t *s = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st, low;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Window counters/samples reset on feedback; switches stay cumulative. */
    ops->on_release(s, TASK_ID_SENSOR, 100u); /* heap 1, one sample */
    CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
    CHECK(impl->context_switches == 1u);
    CHECK(scheduler_collect_stats(s, 110u, &st) == OWL_OK);
    CHECK(st.total_jobs == 1u && st.ready_q_len == 1u);
    CHECK(st.avg_ready_q_x100 == 100u && st.context_switches == 1u);
    CHECK(st.window_ms == 110u && st.utilization_pm == 360u);
    low = ads_stats(110u, 360u, 0u, 0u);
    ops->on_feedback(s, &low);
    CHECK(impl->ads_recover_count == 1 && impl->ads_in_recovery == 0);
    CHECK(impl->heap_size == 1u);
    CHECK(scheduler_collect_stats(s, 150u, &st) == OWL_OK);
    CHECK(st.window_ms == 40u);
    CHECK(st.total_jobs == 0u && st.ready_q_len == 1u);
    CHECK(impl->ready_q_samples == 0u && impl->ready_q_len_acc == 0u);
    CHECK(st.avg_ready_q_x100 == 0u && st.context_switches == 1u);

    ops->on_release(s, TASK_ID_ALGORITHM, 150u); /* heap 2, sample adds 2 */
    CHECK(impl->ready_q_samples == 1u && impl->ready_q_len_acc == 2u);
    CHECK(impl->heap_size == 2u);
    ops->on_feedback(s, NULL);
    CHECK(impl->ready_q_samples == 0u && impl->ready_q_len_acc == 0u);
    CHECK(impl->ads_recover_count == 1); /* ADS state untouched by NULL */
    CHECK(scheduler_collect_stats(s, 160u, &st) == OWL_OK);
    CHECK(st.window_ms == 50u);
    CHECK(st.total_jobs == 0u && st.ready_q_len == 2u);
    CHECK(st.avg_ready_q_x100 == 0u && st.context_switches == 1u);

    /* Unsubscribe: ADS rejection events are not delivered or replayed. */
    st = ads_stats(200u, 360u, 60u, 0u); /* suppress LOW, no compression */
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1);
    CHECK(scheduler_set_event_sink(s, NULL, NULL) == OWL_OK);
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 200u);
    CHECK(seq_count == 0u);
    CHECK(impl->jobs[2].state == JOB_STATE_DROPPED);
    CHECK(impl->ready_q_samples == 0u);
    CHECK(scheduler_set_event_sink(s, seq_capture, NULL) == OWL_OK);
    CHECK(seq_count == 0u); /* no replay of unsubscribed events */
    ops->on_release(s, TASK_ID_MONITOR, 210u);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(0u, 210u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1210u, 10));
    CHECK(seq_expect(1u, 210u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1210u, 10));
    CHECK(impl->ready_q_samples == 0u);
    scheduler_destroy(s);
}

static void test_ads_param_boundaries(void)
{
    static const ads_params_t base = {
        1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u
    };
    static const ads_task_param_t boundary_tasks[2] = {
        {TASK_ID_SENSOR, 100u, 100u, 100u, 31, CRIT_LOW},
        {TASK_ID_MONITOR, 50u, 50u, 1u, 0, CRIT_LOW}
    };
    scheduler_t *s = scheduler_create(SCHED_ADS);
    const scheduler_ops_t *ops;
    ads_params_t cfg;
    ads_task_param_t eff;
    ads_task_param_t many[SCHED_MAX_TASKS];
    unsigned i;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    CHECK(ops != NULL);
    if (ops == NULL) { scheduler_destroy(s); return; }

    /* Valid feedback-parameter boundaries initialize cleanly. */
    cfg = base; cfg.alpha_pct = 1u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.alpha_pct = 100u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.beta_pct = 100u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.miss_th_pm = 0u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.miss_th_pm = 1000u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.recover_th_pm = 0u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.recover_th_pm = 1000u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.recover_miss_th_pm = 0u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.recover_miss_th_pm = 1000u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.queue_th = 0u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.queue_th = 65535u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.recover_windows = 1u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.recover_windows = 255u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.recover_step_pct = 100u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.budget_min_ms = 10u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);
    cfg = base; cfg.period_max_ms = 1000u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_OK); ops->deinit(s);

    /* Invalid feedback-parameter boundaries are rejected atomically. */
    cfg = base; cfg.quantum_ms = 0u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.feedback_window_ms = 0u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.alpha_pct = 0u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.alpha_pct = 101u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.beta_pct = 99u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.recover_step_pct = 99u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.recover_windows = 0u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.miss_th_pm = 1001u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.recover_th_pm = 1001u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.recover_miss_th_pm = 1001u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.budget_min_ms = 11u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);
    cfg = base; cfg.period_max_ms = 999u;
    CHECK(ops->init(s, sample_tasks, 3, &cfg) == OWL_ERR_PARAM);

    /* Task parameter boundaries: B == P, D == P, priority 0 / 31. */
    CHECK(ops->init(s, boundary_tasks, 2, NULL) == OWL_OK);
    CHECK(scheduler_get_effective_param(s, TASK_ID_SENSOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 100u && eff.period_ms == 100u &&
          eff.deadline_ms == 100u && eff.priority == 31);
    ops->deinit(s);

    /* Max valid task count is bounded by unique task IDs 1..TASK_ID_COUNT. */
    memset(many, 0, sizeof(many));
    for (i = 0u; i < (unsigned)TASK_ID_COUNT; ++i) {
        many[i].task_id = (uint16_t)(i + 1u);
        many[i].period_ms = 1000u;
        many[i].deadline_ms = 1000u;
        many[i].budget_ms = 10u;
        many[i].priority = 0;
        many[i].criticality = CRIT_LOW;
    }
    CHECK(ops->init(s, many, TASK_ID_COUNT, NULL) == OWL_OK);
    ops->deinit(s);
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK); /* rejects atomic */
    ops->deinit(s);
    scheduler_destroy(s);
}

static void test_ads_recover_state_edges(void)
{
    static const ads_params_t cfg_k1 = {
        1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 1u, 110u, 0u, 0u
    };
    static const ads_params_t cfg_k255 = {
        1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 255u, 110u, 0u, 0u
    };
    static const ads_params_t cfg_eq = {
        1u, 200u, 70u, 150u, 50u, 960u, 20u, 8u, 1u, 110u, 0u, 0u
    };
    static const ads_task_param_t partial_tasks[3] = {
        {TASK_ID_SENSOR, 100u, 100u, 10u, 24, CRIT_HIGH},
        {TASK_ID_GIMBAL, 1000u, 1000u, 200u, 5, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 1000u, 10, CRIT_LOW}
    };
    static const ads_task_param_t eq_tasks[3] = {
        {TASK_ID_SENSOR, 100u, 100u, 10u, 24, CRIT_HIGH},
        {TASK_ID_GIMBAL, 1000u, 1000u, 400u, 5, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 600u, 10, CRIT_LOW}
    };
    scheduler_t *s;
    sched_impl_t *impl;
    const scheduler_ops_t *ops;
    ads_task_param_t eff;
    load_stats_t st;
    unsigned i;

    /* recover_windows=1 enters recovery immediately and clears suppression. */
    s = make_scheduler(SCHED_ADS, sample_tasks, 3, &cfg_k1);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    impl->effective[2].budget_ms = 5u;
    impl->effective[2].period_ms = 2000u;
    impl->suppressed[2] = 1u;
    st = ads_stats(10u, 360u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 1u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[0] == 0u && impl->suppressed[1] == 0u &&
          impl->suppressed[2] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 6u && eff.period_ms == 1819u);
    scheduler_destroy(s);

    /* U == recover_th is not low-load; U == recover_th - 1 enters recovery. */
    s = make_scheduler(SCHED_ADS, sample_tasks, 3, &cfg_k1);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    impl->suppressed[2] = 1u;
    st = ads_stats(20u, 800u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 0u && impl->ads_in_recovery == 0u);
    CHECK(impl->suppressed[2] == 1u);
    st = ads_stats(30u, 799u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 1u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[2] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    scheduler_destroy(s);

    /* recover_windows=255 saturates at 255 and never wraps around. */
    s = make_scheduler(SCHED_ADS, sample_tasks, 3, &cfg_k255);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    for (i = 0u; i < 254u; ++i) {
        st = ads_stats(i + 1u, 360u, 0u, 0u);
        ops->on_feedback(s, &st);
    }
    CHECK(impl->ads_recover_count == 254u && impl->ads_in_recovery == 0u);
    st = ads_stats(255u, 360u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 255u && impl->ads_in_recovery == 1u);
    st = ads_stats(256u, 360u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 255u && impl->ads_in_recovery == 1u);
    scheduler_destroy(s);

    /* Two compressed LOW tasks recover in priority order per low-load window:
       GIMBAL (slot 1, prio 5) reaches (200, 1026) then initial (200, 1000);
       MONITOR (slot 2, prio 10) is blocked whenever its candidate pushes U
       above 1000, and catches up only on windows where the budget allows. */
    s = make_scheduler(SCHED_ADS, partial_tasks, 3, &cfg_k1);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1300u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 140u && eff.period_ms == 1500u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 700u && eff.period_ms == 1500u);
    CHECK(impl->suppressed[1] == 1u && impl->suppressed[2] == 1u);
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 659u);
    st = ads_stats(100u, 659u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 1u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[1] == 0u && impl->suppressed[2] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 154u && eff.period_ms == 1364u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 770u && eff.period_ms == 1364u);
    st = ads_stats(200u, 700u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 170u && eff.period_ms == 1240u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 847u && eff.period_ms == 1240u);
    st = ads_stats(300u, 700u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 187u && eff.period_ms == 1128u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 847u && eff.period_ms == 1240u);
    st = ads_stats(400u, 700u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 200u && eff.period_ms == 1026u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 847u && eff.period_ms == 1240u);
    st = ads_stats(500u, 700u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 1u && impl->ads_in_recovery == 1u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 200u && eff.period_ms == 1000u);
    CHECK(eff.budget_ms == impl->initial[1].budget_ms &&
          eff.period_ms == impl->initial[1].period_ms);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 847u && eff.period_ms == 1240u);
    scheduler_destroy(s);

    /* Recovery candidate producing U == 1000 is allowed; the next candidate
       producing U > 1000 stops the rest of that window. */
    s = make_scheduler(SCHED_ADS, eq_tasks, 3, &cfg_eq);
    CHECK(s != NULL);
    if (s == NULL) return;
    impl = sched_impl_from_public(s);
    ops = scheduler_get_ops(s);
    CHECK(impl != NULL && ops != NULL);
    if (impl == NULL || ops == NULL) { scheduler_destroy(s); return; }
    impl->effective[1].budget_ms = 300u;
    impl->effective[1].period_ms = 1000u;
    impl->effective[2].budget_ms = 570u;
    impl->effective[2].period_ms = 1000u;
    impl->suppressed[1] = 1u;
    impl->suppressed[2] = 1u;
    st = ads_stats(10u, 959u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 1u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[1] == 0u && impl->suppressed[2] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 330u && eff.period_ms == 1000u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 570u && eff.period_ms == 1000u);
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1000u);
    scheduler_destroy(s);
}

static void test_ads_recovery_cycle(void)
{
    scheduler_t *s = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    ads_task_param_t eff;
    load_stats_t st;
    unsigned i;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Overload (U > 1000) compresses LOW and suppresses admission. */
    st = ads_stats(10u, 1200u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1u);
    CHECK(impl->ads_recover_count == 0u && impl->ads_in_recovery == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 7u && eff.period_ms == 1500u);
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 20u);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(0u, 20u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1020u, 7));
    CHECK(seq_expect(1u, 20u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1020u, 7));
    CHECK(impl->jobs[2].state == JOB_STATE_DROPPED);
    check_state(s, 20u, 1u, 0u, 1u, 0u, 1u, 0u, 0u, 0u, 0u, 0u);

    /* Two low windows are not enough; K-th window recovers admission and
       applies the first recovery step. */
    for (i = 0u; i < 2u; ++i) {
        st = ads_stats(100u + i * 100u, 360u, 0u, 0u);
        ops->on_feedback(s, &st);
    }
    CHECK(impl->ads_recover_count == 2u && impl->ads_in_recovery == 0u);
    CHECK(impl->suppressed[2] == 1u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 7u && eff.period_ms == 1500u);
    st = ads_stats(300u, 360u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 3u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[2] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 8u && eff.period_ms == 1364u);

    /* Recovery reopens admission; the LOW release is admitted and sampled. */
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 310u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, 310u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1310u, 8));
    CHECK(impl->jobs[2].state == JOB_STATE_READY);
    CHECK(impl->heap_size == 1u);
    CHECK(impl->ready_q_samples == 1u && impl->ready_q_len_acc == 1u);
    CHECK(ops->pick_next(s, 311u) == (int)TASK_ID_MONITOR);
    ops->on_job_complete(s, TASK_ID_MONITOR, 312u);
    CHECK(impl->jobs[2].state == JOB_STATE_DONE);
    CHECK(impl->heap_size == 0u);
    CHECK(impl->context_switches == 1u);

    /* Repeated overload compresses further and re-suppresses; each overload
       resets the low-window hysteresis counter. */
    st = ads_stats(400u, 1204u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 0u && impl->ads_in_recovery == 0u);
    CHECK(impl->suppressed[2] == 1u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 5u && eff.period_ms == 2046u);
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 410u);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(0u, 410u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1410u, 5));
    CHECK(seq_expect(1u, 410u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1410u, 5));
    CHECK(impl->jobs[2].state == JOB_STATE_DROPPED);
    st = ads_stats(500u, 1200u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 3u && eff.period_ms == 3069u);
    CHECK(impl->suppressed[2] == 1u);
    for (i = 0u; i < 2u; ++i) {
        st = ads_stats(600u + i * 100u, 360u, 0u, 0u);
        ops->on_feedback(s, &st);
    }
    CHECK(impl->ads_recover_count == 2u && impl->ads_in_recovery == 0u);
    st = ads_stats(800u, 360u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 3u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[2] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 4u && eff.period_ms == 2790u);
    scheduler_destroy(s);

    /* Suppression-only overload (miss trigger, U <= 1000) leaves effective
       params unchanged; recovery clears suppression, overload re-applies it. */
    s = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }
    st = ads_stats(10u, 360u, 60u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    for (i = 0u; i < 3u; ++i) {
        st = ads_stats(100u + i * 100u, 360u, 0u, 0u);
        ops->on_feedback(s, &st);
    }
    CHECK(impl->ads_recover_count == 3u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[2] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    st = ads_stats(400u, 360u, 60u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 0u && impl->ads_in_recovery == 0u);
    CHECK(impl->suppressed[2] == 1u);
    scheduler_destroy(s);
}

static void test_ads_q15_feedback_stats(void)
{
    scheduler_t *s = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    ads_task_param_t eff;
    load_stats_t st;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Suppress LOW via miss trigger (U <= 1000: no compression). */
    st = ads_stats(20u, 360u, 60u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1u);
    CHECK(impl->ads_recover_count == 0u && impl->ads_in_recovery == 0u);

    /* Admitted HIGH release samples ready_q_len; rejected LOW adds stats but
       performs no ready-queue sample. */
    seq_reset();
    ops->on_release(s, TASK_ID_SENSOR, 30u);
    CHECK(impl->ready_q_samples == 1u && impl->ready_q_len_acc == 1u);
    ops->on_release(s, TASK_ID_MONITOR, 40u);
    CHECK(impl->ready_q_samples == 1u && impl->ready_q_len_acc == 1u);
    CHECK(impl->jobs[2].state == JOB_STATE_DROPPED);
    CHECK(impl->heap_size == 1u);
    check_state(s, 40u, 2u, 0u, 1u, 0u, 1u, 0u, 1u, 1u, 100u, 1u);
    CHECK(scheduler_collect_stats(s, 40u, &st) == OWL_OK);
    CHECK(st.total_jobs == 2u && st.miss_jobs == 1u);
    CHECK(st.dropped_jobs == 1u && st.miss_rate_pm == 500u);
    CHECK(st.ready_q_len == 1u && st.avg_ready_q_x100 == 100u);

    /* Feeding the rejected-release window back excludes self-suppressed LOW
       drops from miss_rate, avoiding a positive-feedback suppression loop. */
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[2] == 1u);
    CHECK(impl->ads_recover_count == 1u && impl->ads_in_recovery == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 10u && eff.period_ms == 1000u);
    CHECK(scheduler_collect_stats(s, 40u, &st) == OWL_OK);
    CHECK(st.total_jobs == 0u && st.miss_jobs == 0u && st.dropped_jobs == 0u);
    CHECK(st.miss_rate_pm == 0u && st.ready_q_len == 1u);
    CHECK(impl->ready_q_samples == 0u && impl->ready_q_len_acc == 0u);
    CHECK(impl->context_switches == 0u);
    scheduler_destroy(s);
}

static void test_ads_instance_isolation(void)
{
    static const sched_policy_t policies[4] = {
        SCHED_ADS, SCHED_ADS, SCHED_EDF, SCHED_FIXED_PRIO
    };
    static const ads_task_param_t iso_tasks[4] = {
        {TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH},
        {TASK_ID_ALGORITHM, 100u, 100u, 15u, 20, CRIT_MID},
        {TASK_ID_GIMBAL, 1000u, 1000u, 500u, 10, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 400u, 5, CRIT_LOW}
    };
    scheduler_t *inst[4];
    sched_impl_t *impl[4];
    const scheduler_ops_t *ops[4];
    scheduler_t *reused;
    sched_impl_t *ri;
    ads_task_param_t eff;
    load_stats_t st;
    unsigned i;

    for (i = 0u; i < 4u; ++i)
        inst[i] = make_scheduler(policies[i], iso_tasks, 4, NULL);
    for (i = 0u; i < 4u; ++i) {
        CHECK(inst[i] != NULL);
        impl[i] = sched_impl_from_public(inst[i]);
        ops[i] = scheduler_get_ops(inst[i]);
        CHECK(impl[i] != NULL && ops[i] != NULL);
    }
    if (inst[0] == NULL || inst[1] == NULL || inst[2] == NULL ||
        inst[3] == NULL || impl[0] == NULL || impl[1] == NULL ||
        impl[2] == NULL || impl[3] == NULL || ops[0] == NULL ||
        ops[1] == NULL || ops[2] == NULL || ops[3] == NULL) {
        for (i = 0u; i < 4u; ++i) scheduler_destroy(inst[i]);
        return;
    }

    /* Adaptive feedback on ADS instance 0 must not alter instance 1 or the
       EDF/FP instances in the same static pool. */
    CHECK(scheduler_collect_stats(inst[0], 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1250u);
    ops[0]->on_feedback(inst[0], &st);
    CHECK(impl[0]->suppressed[2] == 1u && impl[0]->suppressed[3] == 1u);
    CHECK(impl[0]->ads_recover_count == 0u && impl[0]->ads_in_recovery == 0u);
    CHECK(scheduler_get_effective_param(inst[0], TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 280u && eff.period_ms == 1500u);
    CHECK(scheduler_get_effective_param(inst[0], TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 350u && eff.period_ms == 1500u);
    for (i = 1u; i < 4u; ++i) {
        CHECK(impl[i]->suppressed[2] == 0u && impl[i]->suppressed[3] == 0u);
        CHECK(impl[i]->ads_recover_count == 0u &&
              impl[i]->ads_in_recovery == 0u);
        CHECK(scheduler_get_effective_param(inst[i], TASK_ID_MONITOR, &eff) == OWL_OK);
        CHECK(eff.budget_ms == 400u && eff.period_ms == 1000u);
        CHECK(scheduler_get_effective_param(inst[i], TASK_ID_GIMBAL, &eff) == OWL_OK);
        CHECK(eff.budget_ms == 500u && eff.period_ms == 1000u);
    }

    /* Admission suppression is instance-local: LOW is rejected only on the
       suppressed ADS instance and admitted on the other three. */
    ops[0]->on_release(inst[0], TASK_ID_MONITOR, 20u);
    CHECK(impl[0]->jobs[3].state == JOB_STATE_DROPPED);
    CHECK(impl[0]->heap_size == 0u);
    for (i = 1u; i < 4u; ++i) {
        ops[i]->on_release(inst[i], TASK_ID_MONITOR, 20u);
        CHECK(impl[i]->jobs[3].state == JOB_STATE_READY);
        CHECK(impl[i]->heap_size == 1u);
    }
    CHECK(scheduler_collect_stats(inst[0], 20u, &st) == OWL_OK);
    CHECK(st.total_jobs == 1u && st.miss_jobs == 1u && st.dropped_jobs == 1u);
    CHECK(st.ready_q_len == 0u && st.avg_ready_q_x100 == 0u);
    CHECK(scheduler_collect_stats(inst[1], 20u, &st) == OWL_OK);
    CHECK(st.total_jobs == 1u && st.miss_jobs == 0u && st.dropped_jobs == 0u);
    CHECK(st.ready_q_len == 1u && st.avg_ready_q_x100 == 100u);

    /* Recovery hysteresis counters and flags are per-ADS-instance. */
    st = ads_stats(30u, 700u, 0u, 0u);
    ops[0]->on_feedback(inst[0], &st);
    CHECK(impl[0]->ads_recover_count == 1u && impl[0]->ads_in_recovery == 0u);
    ops[1]->on_feedback(inst[1], &st);
    ops[1]->on_feedback(inst[1], &st);
    CHECK(impl[1]->ads_recover_count == 2u && impl[1]->ads_in_recovery == 0u);
    CHECK(impl[0]->ads_recover_count == 1u && impl[0]->ads_in_recovery == 0u);
    ops[1]->on_feedback(inst[1], &st);
    CHECK(impl[1]->ads_recover_count == 3u && impl[1]->ads_in_recovery == 1u);
    CHECK(impl[0]->ads_recover_count == 1u && impl[0]->ads_in_recovery == 0u);
    CHECK(impl[1]->jobs[3].state == JOB_STATE_READY);
    CHECK(impl[1]->heap_size == 1u);

    st = ads_stats(40u, 1200u, 60u, 0u);
    ops[0]->on_feedback(inst[0], &st);
    CHECK(impl[0]->ads_recover_count == 0u && impl[0]->ads_in_recovery == 0u);
    CHECK(impl[0]->suppressed[3] == 1u);
    CHECK(scheduler_get_effective_param(inst[0], TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 196u && eff.period_ms == 2250u);
    CHECK(impl[1]->ads_recover_count == 3u && impl[1]->ads_in_recovery == 1u);
    CHECK(impl[1]->jobs[3].state == JOB_STATE_READY);
    CHECK(impl[1]->heap_size == 1u);
    CHECK(scheduler_get_effective_param(inst[1], TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 400u && eff.period_ms == 1000u);

    /* Destroying and reusing slot 0 for ADS resets all ADS state without
       disturbing the still-active ADS instance 1. */
    scheduler_destroy(inst[0]);
    inst[0] = NULL;
    reused = make_scheduler(SCHED_ADS, iso_tasks, 4, NULL);
    CHECK(reused != NULL);
    if (reused != NULL) {
        ri = sched_impl_from_public(reused);
        CHECK(ri != NULL);
        if (ri != NULL) {
            CHECK(ri->ads_recover_count == 0u && ri->ads_in_recovery == 0u);
            for (i = 0u; i < 4u; ++i) CHECK(ri->suppressed[i] == 0u);
            CHECK(ri->heap_size == 0u);
            CHECK(scheduler_get_effective_param(reused, TASK_ID_MONITOR,
                                                &eff) == OWL_OK);
            CHECK(eff.budget_ms == 400u && eff.period_ms == 1000u);
            CHECK(scheduler_collect_stats(reused, 50u, &st) == OWL_OK);
            CHECK(st.total_jobs == 0u && st.miss_jobs == 0u);
        }
    }
    CHECK(impl[1]->ads_recover_count == 3u && impl[1]->ads_in_recovery == 1u);
    CHECK(impl[1]->jobs[3].state == JOB_STATE_READY);
    CHECK(impl[1]->heap_size == 1u);
    scheduler_destroy(reused);
    for (i = 1u; i < 4u; ++i) scheduler_destroy(inst[i]);
}

static void test_ads_overrun_and_backlog(void)
{
    scheduler_t *s = make_scheduler(SCHED_ADS, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Non-suppressed backlog overwrite keeps RELEASE(new) -> MISS(old). */
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    seq_reset();
    ops->on_release(s, TASK_ID_SENSOR, 110u);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(0u, 110u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 210u, 20));
    CHECK(seq_expect(1u, 110u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 200u, 20));
    check_state(s, 110u, 2u, 0u, 1u, 0u, 1u, 0u, 2u, 2u, 100u, 1u);

    /* Budget exhaustion overruns once; complete/slice retries are ignored. */
    CHECK(ops->pick_next(s, 120u) == (int)TASK_ID_SENSOR);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(2u, 120u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 210u, 20));
    ops->on_slice_end(s, TASK_ID_SENSOR, 21u, 130u);
    CHECK(seq_count == 4u);
    CHECK(seq_expect(3u, 130u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 21u, 210u, 0));
    CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
    CHECK(impl->heap_size == 0u);
    check_state(s, 130u, 2u, 0u, 2u, 1u, 1u, 1u, 2u, 3u, 66u, 0u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 140u);
    ops->on_slice_end(s, TASK_ID_SENSOR, 1u, 150u);
    CHECK(seq_count == 4u);
    CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
    check_state(s, 150u, 2u, 0u, 2u, 1u, 1u, 1u, 2u, 3u, 66u, 0u);
    scheduler_destroy(s);
}

static void test_ads_equal_priority_tie(void)
{
    static const ads_params_t cfg_k1 = {
        1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 1u, 110u, 0u, 0u
    };
    static const ads_task_param_t tie_tasks[3] = {
        {TASK_ID_SENSOR, 100u, 100u, 10u, 24, CRIT_HIGH},
        {TASK_ID_GIMBAL, 1000u, 1000u, 600u, 10, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 350u, 10, CRIT_LOW}
    };
    scheduler_t *s = make_scheduler(SCHED_ADS, tie_tasks, 3, &cfg_k1);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    ads_task_param_t eff;
    load_stats_t st;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Equal priority retains slot-index ascending order: slot 1 compresses,
       then U <= 1000 stops before slot 2. */
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1050u);
    ops->on_feedback(s, &st);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 420u && eff.period_ms == 1500u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 350u && eff.period_ms == 1000u);
    CHECK(impl->suppressed[1] == 1u && impl->suppressed[2] == 1u);
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 730u);

    /* Recovery restores slot 1 and leaves uncompressed slot 2 untouched. */
    st = ads_stats(20u, 730u, 0u, 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 1u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[1] == 0u && impl->suppressed[2] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 462u && eff.period_ms == 1364u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 350u && eff.period_ms == 1000u);
    scheduler_destroy(s);
}

/* ---- M2-1C third-stage integration/event boundary tests ---- */

static void test_ads_event_sequence_and_preempt(void)
{
    static const ads_task_param_t preempt_tasks[2] = {
        {TASK_ID_SENSOR, 100u, 50u, 20u, 24, CRIT_HIGH},
        {TASK_ID_ALGORITHM, 100u, 100u, 15u, 20, CRIT_MID}
    };
    static const ads_task_param_t order_tasks[3] = {
        {TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH},
        {TASK_ID_ALGORITHM, 100u, 100u, 15u, 20, CRIT_MID},
        {TASK_ID_MONITOR, 1000u, 1000u, 10u, 8, CRIT_LOW}
    };
    scheduler_t *s;
    sched_impl_t *impl;
    const scheduler_ops_t *ops;

    /* A later release with an earlier deadline preempts a RUNNING job
       logically; START uses the new job's snapshot and PREEMPT the old. */
    s = make_scheduler(SCHED_ADS, preempt_tasks, 2, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    ops->on_release(s, TASK_ID_ALGORITHM, 100u);
    CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_ALGORITHM);
    ops->on_slice_end(s, TASK_ID_ALGORITHM, 5u, 105u);
    ops->on_release(s, TASK_ID_SENSOR, 110u);
    CHECK(seq_count == 3u);
    CHECK(ops->pick_next(s, 110u) == (int)TASK_ID_SENSOR);
    CHECK(seq_count == 5u);
    CHECK(seq_expect(0u, 100u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u, 200u, 15));
    CHECK(seq_expect(1u, 100u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 200u, 15));
    CHECK(seq_expect(2u, 110u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u, 160u, 20));
    CHECK(seq_expect(3u, 110u, TASK_ID_ALGORITHM, LOG_EVT_PREEMPT, 5u, 200u, 10));
    CHECK(seq_expect(4u, 110u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 160u, 20));
    CHECK(impl->jobs[1].state == JOB_STATE_RUNNING);
    CHECK(impl->last_running_task == (int)TASK_ID_SENSOR);
    CHECK(impl->context_switches == 2u);

    ops->on_job_complete(s, TASK_ID_SENSOR, 115u);
    CHECK(ops->pick_next(s, 115u) == (int)TASK_ID_ALGORITHM);
    ops->on_job_complete(s, TASK_ID_ALGORITHM, 120u);
    CHECK(seq_count == 8u);
    CHECK(seq_expect(5u, 115u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 0u, 160u, 20));
    CHECK(seq_expect(6u, 115u, TASK_ID_ALGORITHM, LOG_EVT_START, 5u, 200u, 10));
    CHECK(seq_expect(7u, 120u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 5u, 200u, 10));
    check_state(s, 120u, 2u, 2u, 0u, 0u, 0u, 3u, 4u, 4u, 100u, 0u);
    scheduler_destroy(s);

    /* Expiry cleanup emits MISS before logical PREEMPT and START; OVERRUN
       then completes the ADS six-event coverage through the value-copy sink. */
    s = make_scheduler(SCHED_ADS, order_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    ops->on_release(s, TASK_ID_MONITOR, 0u);
    CHECK(ops->pick_next(s, 0u) == (int)TASK_ID_MONITOR);
    ops->on_release(s, TASK_ID_SENSOR, 10u);
    ops->on_release(s, TASK_ID_ALGORITHM, 200u);
    seq_reset();
    CHECK(ops->pick_next(s, 250u) == (int)TASK_ID_ALGORITHM);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(0u, 250u, TASK_ID_SENSOR, LOG_EVT_MISS, 0u, 110u, 20));
    CHECK(seq_expect(1u, 250u, TASK_ID_MONITOR, LOG_EVT_PREEMPT, 0u, 1000u, 10));
    CHECK(seq_expect(2u, 250u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u, 300u, 15));
    CHECK(impl->jobs[0].state == JOB_STATE_DROPPED);
    CHECK(impl->jobs[1].state == JOB_STATE_RUNNING);
    CHECK(impl->jobs[2].state == JOB_STATE_RUNNING);

    ops->on_slice_end(s, TASK_ID_ALGORITHM, 16u, 260u);
    CHECK(seq_count == 4u);
    CHECK(seq_expect(3u, 260u, TASK_ID_ALGORITHM, LOG_EVT_OVERRUN, 16u, 300u, 0));
    CHECK(impl->jobs[1].state == JOB_STATE_OVERRUN);
    CHECK(ops->pick_next(s, 270u) == (int)TASK_ID_MONITOR);
    ops->on_job_complete(s, TASK_ID_MONITOR, 280u);
    CHECK(seq_count == 6u);
    CHECK(seq_expect(4u, 270u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1000u, 10));
    CHECK(seq_expect(5u, 280u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 0u, 1000u, 10));
    CHECK(impl->jobs[2].state == JOB_STATE_DONE);
    check_state(s, 280u, 3u, 1u, 2u, 1u, 1u, 3u, 9u, 6u, 150u, 0u);
    scheduler_destroy(s);
}

static void test_ads_feedback_recovery_integration(void)
{
    static const ads_task_param_t flow_tasks[4] = {
        {TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH},
        {TASK_ID_ALGORITHM, 100u, 100u, 15u, 20, CRIT_MID},
        {TASK_ID_GIMBAL, 1000u, 1000u, 500u, 10, CRIT_LOW},
        {TASK_ID_MONITOR, 1000u, 1000u, 400u, 5, CRIT_LOW}
    };
    scheduler_t *s;
    sched_impl_t *impl;
    const scheduler_ops_t *ops;
    ads_task_param_t eff;
    load_stats_t st;

    s = make_scheduler(SCHED_ADS, flow_tasks, 4, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* A LOW job released before feedback keeps its release-time snapshot
       through compression and recovery, then completes with that budget. */
    ops->on_release(s, TASK_ID_GIMBAL, 0u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, 0u, TASK_ID_GIMBAL, LOG_EVT_RELEASE, 0u, 1000u, 500));
    CHECK(ops->pick_next(s, 0u) == (int)TASK_ID_GIMBAL);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(1u, 0u, TASK_ID_GIMBAL, LOG_EVT_START, 0u, 1000u, 500));
    ops->on_slice_end(s, TASK_ID_GIMBAL, 10u, 10u);
    CHECK(impl->jobs[2].executed_ms == 10u);

    /* Real collect_stats output drives overload compression (U=1250). */
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1250u && st.total_jobs == 1u);
    CHECK(st.ready_q_len == 1u && st.avg_ready_q_x100 == 100u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[0] == 0u && impl->suppressed[1] == 0u);
    CHECK(impl->suppressed[2] == 1u && impl->suppressed[3] == 1u);
    CHECK(impl->ads_recover_count == 0u && impl->ads_in_recovery == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 280u && eff.period_ms == 1500u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 350u && eff.period_ms == 1500u);
    CHECK(impl->jobs[2].budget_ms == 500u && impl->jobs[2].deadline_ms == 1000u);
    CHECK(impl->jobs[2].state == JOB_STATE_RUNNING && impl->heap_size == 1u);
    CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 769u && st.total_jobs == 0u);
    CHECK(st.avg_ready_q_x100 == 0u && st.context_switches == 1u);

    /* An in-heap LOW job is not dropped by suppression and is idempotent. */
    ops->on_slice_end(s, TASK_ID_GIMBAL, 5u, 15u);
    CHECK(impl->jobs[2].executed_ms == 15u);
    seq_reset();
    CHECK(ops->pick_next(s, 15u) == (int)TASK_ID_GIMBAL);
    CHECK(seq_count == 0u && impl->context_switches == 1u);

    /* A new LOW release is rejected with the compressed effective budget. */
    ops->on_release(s, TASK_ID_MONITOR, 25u);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(0u, 25u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1025u, 280));
    CHECK(seq_expect(1u, 25u, TASK_ID_MONITOR, LOG_EVT_MISS, 0u, 1025u, 280));
    CHECK(impl->jobs[3].state == JOB_STATE_DROPPED && impl->heap_size == 1u);
    check_state(s, 25u, 1u, 0u, 1u, 0u, 1u, 1u, 0u, 0u, 0u, 1u);

    /* Clear the rejected-release window without disturbing ADS state. */
    ops->on_feedback(s, NULL);
    CHECK(impl->suppressed[2] == 1u && impl->suppressed[3] == 1u);

    /* Three real low-load windows enter recovery on the K-th window. */
    CHECK(scheduler_collect_stats(s, 40u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 769u && st.total_jobs == 0u && st.miss_jobs == 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 1u && impl->ads_in_recovery == 0u);
    CHECK(impl->suppressed[2] == 1u && impl->suppressed[3] == 1u);
    CHECK(scheduler_collect_stats(s, 140u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 769u && st.total_jobs == 0u && st.miss_jobs == 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 2u && impl->ads_in_recovery == 0u);
    CHECK(impl->suppressed[2] == 1u && impl->suppressed[3] == 1u);
    CHECK(scheduler_collect_stats(s, 240u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 769u && st.total_jobs == 0u && st.miss_jobs == 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->ads_recover_count == 3u && impl->ads_in_recovery == 1u);
    CHECK(impl->suppressed[2] == 0u && impl->suppressed[3] == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 308u && eff.period_ms == 1364u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_GIMBAL, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 385u && eff.period_ms == 1364u);

    /* The old job still completes using its original 500 ms budget snapshot. */
    seq_reset();
    CHECK(ops->pick_next(s, 240u) == (int)TASK_ID_GIMBAL);
    CHECK(seq_count == 0u);
    ops->on_job_complete(s, TASK_ID_GIMBAL, 250u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, 250u, TASK_ID_GIMBAL, LOG_EVT_COMPLETE, 15u, 1000u, 485));
    CHECK(impl->jobs[2].state == JOB_STATE_DONE && impl->heap_size == 0u);

    /* Recovery reopens LOW admission and new jobs use recovered parameters. */
    seq_reset();
    ops->on_release(s, TASK_ID_MONITOR, 260u);
    CHECK(seq_count == 1u);
    CHECK(seq_expect(0u, 260u, TASK_ID_MONITOR, LOG_EVT_RELEASE, 0u, 1260u, 308));
    CHECK(impl->jobs[3].state == JOB_STATE_READY && impl->heap_size == 1u);
    CHECK(impl->ready_q_samples == 2u && impl->ready_q_len_acc == 1u);
    CHECK(ops->pick_next(s, 260u) == (int)TASK_ID_MONITOR);
    CHECK(seq_count == 2u);
    CHECK(seq_expect(1u, 260u, TASK_ID_MONITOR, LOG_EVT_START, 0u, 1260u, 308));
    ops->on_slice_end(s, TASK_ID_MONITOR, 4u, 265u);
    CHECK(impl->jobs[3].executed_ms == 4u);
    ops->on_job_complete(s, TASK_ID_MONITOR, 270u);
    CHECK(seq_count == 3u);
    CHECK(seq_expect(2u, 270u, TASK_ID_MONITOR, LOG_EVT_COMPLETE, 4u, 1260u, 304));
    CHECK(impl->jobs[3].state == JOB_STATE_DONE && impl->heap_size == 0u);

    /* Release and terminal events may fall in different feedback windows. */
    CHECK(scheduler_collect_stats(s, 270u, &st) == OWL_OK);
    CHECK(st.window_ms == 30u && st.utilization_pm == 857u);
    CHECK(st.total_jobs == 1u && st.completed_jobs == 2u);
    CHECK(st.miss_jobs == 0u && st.overrun_jobs == 0u && st.dropped_jobs == 0u);
    CHECK(st.miss_rate_pm == 0u && st.overrun_rate_pm == 0u);
    CHECK(st.ready_q_len == 0u && st.avg_ready_q_x100 == 33u);
    CHECK(st.context_switches == 2u);
    CHECK(impl->ready_q_samples == 3u && impl->ready_q_len_acc == 1u);
    CHECK(impl->ads_recover_count == 3u && impl->ads_in_recovery == 1u);
    scheduler_destroy(s);
}

static void test_ads_default_budget_floor(void)
{
    static const ads_task_param_t floor_tasks[2] = {
        {TASK_ID_SENSOR, 100u, 100u, 100u, 24, CRIT_HIGH},
        {TASK_ID_MONITOR, 1000u, 1000u, 1u, 8, CRIT_LOW}
    };
    scheduler_t *s = make_scheduler(SCHED_ADS, floor_tasks, 2, NULL);
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    ads_task_param_t eff;
    load_stats_t st;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Default budget_min_ms=0 still floors compressed B at 1 ms (not 0). */
    CHECK(scheduler_collect_stats(s, 0u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1001u);
    ops->on_feedback(s, &st);
    CHECK(impl->suppressed[1] == 1u);
    CHECK(impl->ads_recover_count == 0u && impl->ads_in_recovery == 0u);
    CHECK(scheduler_get_effective_param(s, TASK_ID_MONITOR, &eff) == OWL_OK);
    CHECK(eff.budget_ms == 1u && eff.period_ms == 1500u);
    CHECK(scheduler_collect_stats(s, 0u, &st) == OWL_OK);
    CHECK(st.utilization_pm == 1000u);
    scheduler_destroy(s);
}

/* ---- M2-1D first-stage boundary and defensive tests ---- */

static void test_init_boundaries_m2_1d(void)
{
    scheduler_t *s = scheduler_create(SCHED_FIFO);
    ads_task_param_t bad[SCHED_MAX_TASKS];
    sched_impl_t *impl;
    const scheduler_ops_t *ops;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* Boundaries not covered by test_init_validation(). */
    CHECK(ops->init(s, sample_tasks, -1, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].task_id = 0u;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].task_id = (uint16_t)(TASK_ID_COUNT + 1);
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].deadline_ms = 0u;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].budget_ms = bad[0].period_ms + 1u;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);
    memcpy(bad, sample_tasks, sizeof(sample_tasks));
    bad[0].priority = -1;
    CHECK(ops->init(s, bad, 3, NULL) == OWL_ERR_PARAM);

    /* Every rejected init was atomic; a valid init still succeeds. */
    CHECK(impl->initialized == 0u && impl->heap_size == 0u);
    CHECK(impl->window_total_jobs == 0u && impl->ready_q_samples == 0u);
    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
    ops->deinit(s);
    scheduler_destroy(s);
}

static void test_public_api_boundaries_m2_1d(void)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;
    ads_task_param_t eff;
    unsigned captured = 0u;

    CHECK(scheduler_get_ops(NULL) == NULL);
    CHECK(scheduler_create((sched_policy_t)-1) == NULL);
    CHECK(scheduler_collect_stats(NULL, 0u, &st) == OWL_ERR_PARAM);
    CHECK(scheduler_get_effective_param(NULL, TASK_ID_SENSOR, &eff)
          == OWL_ERR_PARAM);
    CHECK(scheduler_set_event_sink(NULL, event_capture, &captured)
          == OWL_ERR_PARAM);

    s = scheduler_create(SCHED_ADS);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    /* NULL argument checks take precedence; state checks follow when valid. */
    CHECK(scheduler_collect_stats(s, 0u, NULL) == OWL_ERR_PARAM);
    CHECK(scheduler_get_effective_param(s, TASK_ID_SENSOR, NULL)
          == OWL_ERR_PARAM);
    CHECK(scheduler_get_effective_param(s, 0u, &eff) == OWL_ERR_PARAM);
    CHECK(scheduler_get_effective_param(s, (uint16_t)(TASK_ID_COUNT + 1),
                                        &eff) == OWL_ERR_PARAM);
    CHECK(scheduler_get_effective_param(s, TASK_ID_SENSOR, &eff)
          == OWL_ERR_STATE);
    CHECK(scheduler_set_event_sink(s, event_capture, &captured)
          == OWL_ERR_STATE);
    CHECK(impl->event_sink == NULL && impl->event_user == NULL);

    CHECK(ops->init(s, sample_tasks, 3, NULL) == OWL_OK);
    CHECK(scheduler_get_effective_param(s, 0u, &eff) == OWL_ERR_PARAM);
    CHECK(scheduler_get_effective_param(s, (uint16_t)(TASK_ID_COUNT + 1),
                                        &eff) == OWL_ERR_PARAM);
    CHECK(scheduler_get_effective_param(s, TASK_ID_SENSOR, &eff) == OWL_OK);
    CHECK(eff.task_id == TASK_ID_SENSOR && eff.period_ms == 100u);
    CHECK(eff.deadline_ms == 100u && eff.budget_ms == 20u);
    CHECK(eff.priority == 24 && eff.criticality == CRIT_HIGH);

    CHECK(scheduler_set_event_sink(s, event_capture, &captured) == OWL_OK);
    CHECK(impl->event_sink == event_capture && impl->event_user == &captured);
    CHECK(scheduler_set_event_sink(s, NULL, &captured) == OWL_OK);
    CHECK(impl->event_sink == NULL && impl->event_user == NULL);
    CHECK(captured == 0u);
    scheduler_destroy(s);
}

static void test_pool_reuse_all_policies_m2_1d(void)
{
    scheduler_t *inst[SCHED_MAX_INSTANCES];
    load_stats_t st;
    unsigned cycle, i;

    /* Fill, use and destroy all four policies twice in sequence. */
    for (cycle = 0u; cycle < 2u; ++cycle) {
        for (i = 0u; i < SCHED_MAX_INSTANCES; ++i) {
            inst[i] = scheduler_create((sched_policy_t)i);
            CHECK(inst[i] != NULL);
        }
        CHECK(scheduler_create(SCHED_FIFO) == NULL);
        CHECK(scheduler_create(SCHED_ADS) == NULL);
        for (i = 0u; i < SCHED_MAX_INSTANCES; ++i) {
            sched_impl_t *impl;
            const scheduler_ops_t *ops;
            if (inst[i] == NULL) continue;
            ops = scheduler_get_ops(inst[i]);
            impl = sched_impl_from_public(inst[i]);
            CHECK(ops != NULL && impl != NULL);
            if (ops == NULL || impl == NULL) continue;
            CHECK(ops->name != NULL && ops->name[0] != '\0');
            CHECK(impl->initialized == 0u && impl->heap_size == 0u);
            CHECK(impl->window_total_jobs == 0u && impl->ready_q_samples == 0u);
            CHECK(ops->init(inst[i], sample_tasks, 3, NULL) == OWL_OK);
            CHECK(impl->policy == (sched_policy_t)i);
            ops->on_release(inst[i], TASK_ID_SENSOR, 100u);
            CHECK(ops->pick_next(inst[i], 100u) == (int)TASK_ID_SENSOR);
            ops->on_job_complete(inst[i], TASK_ID_SENSOR, 101u);
            CHECK(scheduler_collect_stats(inst[i], 101u, &st) == OWL_OK);
            CHECK(st.total_jobs == 1u && st.completed_jobs == 1u);
            CHECK(st.context_switches == 1u && st.ready_q_len == 0u);
            CHECK(st.avg_ready_q_x100 == 50u);
        }
        for (i = 0u; i < SCHED_MAX_INSTANCES; ++i) {
            if (inst[i] == NULL) continue;
            CHECK(scheduler_get_ops(inst[i]) != NULL);
            scheduler_destroy(inst[i]);
            CHECK(scheduler_get_ops(inst[i]) == NULL);
            inst[i] = NULL;
        }
    }
}

static void test_window_and_idle_boundaries_m2_1d(void)
{
    const uint32_t quiet_ms = 4000000000u;
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    /* Feedback window boundary exact hit (200 ms) and read-only collect. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    CHECK(impl->window_start_ms == 0u);
    ops->on_release(s, TASK_ID_SENSOR, 0u);
    CHECK(ops->pick_next(s, 0u) == (int)TASK_ID_SENSOR);
    ops->on_job_complete(s, TASK_ID_SENSOR, 1u);
    CHECK(seq_count == 3u);
    CHECK(scheduler_collect_stats(s, 199u, &st) == OWL_OK);
    CHECK(st.window_ms == 199u && st.total_jobs == 1u);
    CHECK(st.completed_jobs == 1u && st.avg_ready_q_x100 == 50u);
    CHECK(scheduler_collect_stats(s, 200u, &st) == OWL_OK);
    CHECK(st.window_ms == 200u && st.total_jobs == 1u);
    CHECK(st.completed_jobs == 1u && st.context_switches == 1u);
    ops->on_feedback(s, &st);
    CHECK(impl->window_start_ms == 200u);
    CHECK(scheduler_collect_stats(s, 399u, &st) == OWL_OK);
    CHECK(st.window_ms == 199u && st.total_jobs == 0u);
    CHECK(scheduler_collect_stats(s, 400u, &st) == OWL_OK);
    CHECK(st.window_ms == 200u && st.total_jobs == 0u);
    CHECK(st.avg_ready_q_x100 == 0u && st.context_switches == 1u);
    ops->on_feedback(s, &st);
    CHECK(impl->window_start_ms == 400u && seq_count == 3u);
    scheduler_destroy(s);

    /* Long idle: 4,000,000,000 ms with no jobs keeps stats/events clean. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    CHECK(scheduler_collect_stats(s, quiet_ms, &st) == OWL_OK);
    CHECK(st.now_ms == quiet_ms && st.window_ms == quiet_ms);
    CHECK(st.total_jobs == 0u && st.completed_jobs == 0u);
    CHECK(st.miss_jobs == 0u && st.overrun_jobs == 0u);
    CHECK(st.dropped_jobs == 0u && st.miss_rate_pm == 0u);
    CHECK(st.overrun_rate_pm == 0u && st.utilization_pm == 360u);
    CHECK(st.ready_q_len == 0u && st.avg_ready_q_x100 == 0u);
    CHECK(st.context_switches == 0u && seq_count == 0u);
    ops->on_feedback(s, &st);
    CHECK(impl->window_start_ms == quiet_ms);
    CHECK(scheduler_collect_stats(s, quiet_ms + 150u, &st) == OWL_OK);
    CHECK(st.window_ms == 150u && st.total_jobs == 0u && seq_count == 0u);

    ops->on_release(s, TASK_ID_SENSOR, quiet_ms + 150u);
    CHECK(seq_count == 1u);
    CHECK(ops->pick_next(s, quiet_ms + 150u) == (int)TASK_ID_SENSOR);
    ops->on_job_complete(s, TASK_ID_SENSOR, quiet_ms + 150u);
    CHECK(seq_count == 3u);
    CHECK(scheduler_collect_stats(s, quiet_ms + 350u, &st) == OWL_OK);
    CHECK(st.window_ms == 350u && st.total_jobs == 1u);
    CHECK(st.completed_jobs == 1u && st.context_switches == 1u);
    CHECK(st.ready_q_len == 0u);
    scheduler_destroy(s);
}

static void test_full_backlog_and_overwrite_m2_1d(void)
{
    ads_task_param_t full[TASK_ID_COUNT];
    const uint32_t base_release = 100u;
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    uint64_t acc;
    uint32_t avg;
    unsigned i;

    for (i = 0u; i < (unsigned)TASK_ID_COUNT; ++i) {
        full[i].task_id = (uint16_t)(i + 1u);
        full[i].period_ms = 1000u;
        full[i].deadline_ms = 1000u;
        full[i].budget_ms = 10u;
        full[i].priority = 0;
        full[i].criticality = CRIT_LOW;
    }

    /* Max legal unique tasks (TASK_ID_COUNT) all released simultaneously. */
    s = make_scheduler(SCHED_FIFO, full, TASK_ID_COUNT, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    for (i = 0u; i < (unsigned)TASK_ID_COUNT; ++i)
        ops->on_release(s, (uint16_t)(i + 1u), base_release);
    CHECK(seq_count == (unsigned)TASK_ID_COUNT);
    CHECK(impl->heap_size == (uint8_t)TASK_ID_COUNT);
    CHECK(impl->ready_q_samples == (uint32_t)TASK_ID_COUNT);
    acc = (uint64_t)TASK_ID_COUNT * ((uint64_t)TASK_ID_COUNT + 1u) / 2u;
    avg = (uint32_t)((acc * 100u) / (uint32_t)TASK_ID_COUNT);
    check_state(s, base_release, (uint32_t)TASK_ID_COUNT, 0u, 0u, 0u, 0u,
                0u, acc, (uint32_t)TASK_ID_COUNT, avg,
                (uint32_t)TASK_ID_COUNT);

    for (i = 0u; i < (unsigned)TASK_ID_COUNT; ++i) {
        uint16_t tid = (uint16_t)(i + 1u);
        unsigned start_idx = (unsigned)TASK_ID_COUNT + 2u * i;
        CHECK(ops->pick_next(s, base_release) == (int)tid);
        CHECK(seq_count == start_idx + 1u);
        CHECK(seq_expect(start_idx, base_release, tid, LOG_EVT_START, 0u,
                         base_release + 1000u, 10));
        ops->on_job_complete(s, tid, base_release);
        CHECK(seq_count == start_idx + 2u);
        CHECK(seq_expect(start_idx + 1u, base_release, tid,
                         LOG_EVT_COMPLETE, 0u, base_release + 1000u, 10));
    }
    acc += (uint64_t)(TASK_ID_COUNT - 1u) * (uint64_t)TASK_ID_COUNT / 2u;
    avg = (uint32_t)((acc * 100u) / (2u * (uint32_t)TASK_ID_COUNT));
    check_state(s, base_release, (uint32_t)TASK_ID_COUNT,
                (uint32_t)TASK_ID_COUNT, 0u, 0u, 0u,
                (uint32_t)TASK_ID_COUNT, acc, 2u * (uint32_t)TASK_ID_COUNT,
                avg, 0u);
    scheduler_destroy(s);

    /* Same task overwritten 20 times while its job stays READY. */
    s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    impl = sched_impl_from_public(s);
    CHECK(ops != NULL && impl != NULL);
    if (ops == NULL || impl == NULL) { scheduler_destroy(s); return; }

    for (i = 0u; i < 20u; ++i) {
        uint32_t t = 100u + i * 10u;
        seq_reset();
        ops->on_release(s, TASK_ID_SENSOR, t);
        CHECK(impl->jobs[0].state == JOB_STATE_READY);
        CHECK(impl->jobs[0].job_id == i + 1u);
        CHECK(impl->jobs[0].release_ms == t);
        CHECK(impl->jobs[0].deadline_ms == t + 100u);
        CHECK(impl->heap_size == 1u);
        if (i == 0u) {
            CHECK(seq_count == 1u);
            CHECK(seq_expect(0u, t, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u,
                             t + 100u, 20));
        } else {
            CHECK(seq_count == 2u);
            CHECK(seq_expect(0u, t, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u,
                             t + 100u, 20));
            CHECK(seq_expect(1u, t, TASK_ID_SENSOR, LOG_EVT_MISS, 0u,
                             t + 90u, 20));
        }
    }
    CHECK(impl->next_job_id == 21u);
    CHECK(impl->last_running_task == -1);
    CHECK(impl->ready_q_samples == 20u && impl->ready_q_len_acc == 20u);
    check_state(s, 290u, 20u, 0u, 19u, 0u, 19u, 0u, 20u, 20u, 100u, 1u);
    scheduler_destroy(s);
}

static void test_event_callback_copy_contract_m2_1d(void)
{
    scheduler_t *s = make_scheduler(SCHED_FIFO, sample_tasks, 3, NULL);
    const scheduler_ops_t *ops;
    exec_log_t saved;

    CHECK(s != NULL);
    if (s == NULL) return;
    ops = scheduler_get_ops(s);
    CHECK(ops != NULL);
    if (ops == NULL) { scheduler_destroy(s); return; }

    /* Contract pattern (design 4.3/R14): the sink only copies events by value
       and counts; it never calls scheduler APIs/ops. Reentrant calls are
       forbidden caller errors (undefined behavior) and are not invoked; the
       core intentionally has no recursion guard. */
    ops->on_release(s, TASK_ID_SENSOR, 100u);
    CHECK(ops->pick_next(s, 100u) == (int)TASK_ID_SENSOR);
    ops->on_slice_end(s, TASK_ID_SENSOR, 5u, 105u);
    ops->on_job_complete(s, TASK_ID_SENSOR, 106u);
    CHECK(seq_count == 3u);
    saved = seq_log[0];
    CHECK(saved.time_ms == 100u && saved.task_id == TASK_ID_SENSOR);
    CHECK(saved.event == LOG_EVT_RELEASE && saved.deadline_ms == 200u);
    CHECK(saved.budget_left == 20);

    /* Later events reuse the core's stack temporary; copied values stay put. */
    ops->on_release(s, TASK_ID_ALGORITHM, 200u);
    CHECK(ops->pick_next(s, 200u) == (int)TASK_ID_ALGORITHM);
    ops->on_job_complete(s, TASK_ID_ALGORITHM, 210u);
    CHECK(seq_count == 6u);
    CHECK(saved.time_ms == 100u && saved.task_id == TASK_ID_SENSOR);
    CHECK(saved.event == LOG_EVT_RELEASE && saved.deadline_ms == 200u);
    CHECK(saved.budget_left == 20);
    CHECK(seq_expect(0u, 100u, TASK_ID_SENSOR, LOG_EVT_RELEASE, 0u,
                     200u, 20));
    CHECK(seq_expect(1u, 100u, TASK_ID_SENSOR, LOG_EVT_START, 0u, 200u, 20));
    CHECK(seq_expect(2u, 106u, TASK_ID_SENSOR, LOG_EVT_COMPLETE, 5u,
                     200u, 15));
    CHECK(seq_expect(3u, 200u, TASK_ID_ALGORITHM, LOG_EVT_RELEASE, 0u,
                     300u, 15));
    CHECK(seq_expect(4u, 200u, TASK_ID_ALGORITHM, LOG_EVT_START, 0u,
                     300u, 15));
    CHECK(seq_expect(5u, 210u, TASK_ID_ALGORITHM, LOG_EVT_COMPLETE, 0u,
                     300u, 15));
    scheduler_destroy(s);
}

static void test_budget_exhausted_branches(void)
{
    const ads_task_param_t t[1] = {
        { TASK_ID_SENSOR, 100u, 100u, 10u, 10, CRIT_HIGH }
    };
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sched_impl_t *impl;
    load_stats_t st;

    /* Branch A: slice == budget immediately followed by on_job_complete -> DONE. */
    s = make_scheduler(SCHED_EDF, t, 1, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        ops->on_release(s, TASK_ID_SENSOR, 0u);
        CHECK(ops->pick_next(s, 0u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 10u, 10u);
        CHECK(impl->jobs[0].state == JOB_STATE_RUNNING);
        ops->on_job_complete(s, TASK_ID_SENSOR, 10u);
        CHECK(impl->jobs[0].state == JOB_STATE_DONE);
        CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
        CHECK(st.completed_jobs == 1u && st.overrun_jobs == 0u && st.miss_jobs == 0u);
        scheduler_destroy(s);
    }

    /* Branch B: slice == budget without on_job_complete -> pick_next marks OVERRUN and refuses reschedule. */
    s = make_scheduler(SCHED_EDF, t, 1, NULL);
    CHECK(s != NULL);
    if (s != NULL) {
        ops = scheduler_get_ops(s);
        impl = sched_impl_from_public(s);
        seq_reset();
        ops->on_release(s, TASK_ID_SENSOR, 0u);
        CHECK(ops->pick_next(s, 0u) == (int)TASK_ID_SENSOR);
        ops->on_slice_end(s, TASK_ID_SENSOR, 10u, 10u);
        CHECK(ops->pick_next(s, 10u) == -1);
        CHECK(impl->jobs[0].state == JOB_STATE_OVERRUN);
        CHECK(impl->heap_size == 0u && impl->last_running_task == -1);
        CHECK(scheduler_collect_stats(s, 10u, &st) == OWL_OK);
        CHECK(st.completed_jobs == 0u && st.overrun_jobs == 1u && st.miss_jobs == 1u);
        CHECK(seq_expect(2u, 10u, TASK_ID_SENSOR, LOG_EVT_OVERRUN, 10u, 100u, 0));
        scheduler_destroy(s);
    }
}

int main(void)
{
    static const sched_policy_t common_policies[] = {
        SCHED_FIFO, SCHED_FIXED_PRIO, SCHED_EDF
    };
    unsigned i;

    printf("[info] sizeof(sched_impl_t)=%zu B; four impls=%zu B; "
           "sizeof(scheduler_t)=%zu B; static pool=%zu B\n",
           sizeof(sched_impl_t), sizeof(sched_impl_t) * (size_t)SCHED_MAX_INSTANCES,
           sizeof(scheduler_t), sizeof(scheduler_t) * (size_t)SCHED_MAX_INSTANCES);
    test_public_lifecycle();
    test_init_validation();
    test_heap();
    for (i = 0u; i < 3u; ++i) {
        sched_policy_t policy = common_policies[i];
        test_common_safe_calls(policy);
        test_common_basic_chain(policy);
        test_common_event_sink(policy);
        test_common_overwrite(policy);
        test_common_overwrite_overrun(policy);
        test_common_expire(policy);
        test_common_overrun(policy);
        test_common_complete_normal(policy);
        test_common_switch_after_terminal(policy);
        test_common_preempt_new_job(policy);
        test_common_stats_feedback(policy);
        test_common_reinit_policy(policy);
        test_common_saturation(policy);
        test_common_multi_expire(policy);
        test_common_ready_slice_boundary(policy);
    }
    test_common_multi_instance();
    test_fifo_dedicated();
    test_fp_dedicated();
    test_edf_dedicated();
    test_ads_overload_compress();
    test_ads_overload_other_triggers();
    test_ads_edf_equivalence();
    test_ads_reject_admission();
    test_ads_recover_hysteresis();
    test_ads_recover_bounds();
    test_ads_overflow_saturation();
    test_ads_stats_sink();
    test_ads_param_boundaries();
    test_ads_recover_state_edges();
    test_ads_recovery_cycle();
    test_ads_q15_feedback_stats();
    test_ads_instance_isolation();
    test_ads_overrun_and_backlog();
    test_ads_equal_priority_tie();
    test_ads_event_sequence_and_preempt();
    test_ads_feedback_recovery_integration();
    test_ads_default_budget_floor();
    test_init_boundaries_m2_1d();
    test_public_api_boundaries_m2_1d();
    test_pool_reuse_all_policies_m2_1d();
    test_window_and_idle_boundaries_m2_1d();
    test_full_backlog_and_overwrite_m2_1d();
    test_event_callback_copy_contract_m2_1d();
    test_budget_exhausted_branches();
    if (failures != 0) {
        printf("[result] %d failure(s)\n", failures);
        return 1;
    }
    printf("[result] all scheduler M2-1A checks passed (%u checks)\n", checks);
    return 0;
}

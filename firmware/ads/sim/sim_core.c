#include <string.h>
#include "sim_core.h"

typedef struct {
    uint8_t active;
    uint8_t finished;
    uint32_t id;
    uint32_t release;
    uint32_t demand;
    uint32_t ran;
    uint32_t first_start;
} sim_job_t;

/* Stateless per-job hash bound to (seed, task_id, release_ms) so cross-policy
   comparisons share identical demand samples for every common release. */
static uint32_t job_rng(uint32_t seed, uint16_t task_id, uint32_t release_ms)
{
    uint32_t x = seed ^ ((uint32_t)task_id * 0x9e3779b1u) ^ (release_ms * 0x85ebca6bu);
    if (x == 0u) x = 0x6d2b79f5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x;
}

void sim_record_first_start(sim_job_record_t *record, uint32_t time_ms)
{
    if (record && !record->started) {
        record->start_ms = time_ms;
        record->started = 1u;
    }
}

static void event_sink(void *user, const exec_log_t *ev)
{
    sim_result_t *r = (sim_result_t *)user;
    sim_event_t *e;
    if (r->event_count >= SIM_MAX_EVENTS) { r->overflow = 1u; return; }
    e = &r->events[r->event_count++];
    memset(e, 0, sizeof(*e));
    e->time_ms = ev->time_ms; e->task_id = ev->task_id; e->event = (uint8_t)ev->event;
    if (ev->task_id <= SIM_MAX_TASKS && ev->event == LOG_EVT_RELEASE) {
        r->previous_job_id[ev->task_id] = r->task_active[ev->task_id] ? r->current_job_id[ev->task_id] : 0u;
        r->current_job_id[ev->task_id] = ++r->next_job_id;
        r->task_active[ev->task_id] = 1u;
    }
    if (ev->task_id <= SIM_MAX_TASKS && ev->event == LOG_EVT_MISS && r->previous_job_id[ev->task_id]) {
        e->job_id = r->previous_job_id[ev->task_id]; r->previous_job_id[ev->task_id] = 0u;
    } else e->job_id = ev->task_id <= SIM_MAX_TASKS ? r->current_job_id[ev->task_id] : 0u;
    e->exec_ms = ev->exec_ms;
    if (ev->event == LOG_EVT_START) r->start_events++;
    e->deadline_ms = ev->deadline_ms; e->budget_ms = ev->budget_left > 0 ? (uint32_t)ev->budget_left : 0u;
    e->release_ms = ev->time_ms;
    if (e->job_id > 0u && e->job_id <= SIM_MAX_EVENTS) {
        sim_job_record_t *record = &r->job_records[e->job_id - 1u];
        if (ev->event == LOG_EVT_RELEASE) {
            memset(record, 0, sizeof(*record));
            record->id = e->job_id;
            record->task_id = ev->task_id;
            record->release_ms = ev->time_ms;
            record->deadline_ms = ev->deadline_ms;
            record->budget_ms = e->budget_ms;
        } else if (ev->event == LOG_EVT_START) {
            sim_record_first_start(record, ev->time_ms);
        } else if (ev->event == LOG_EVT_COMPLETE || ev->event == LOG_EVT_MISS || ev->event == LOG_EVT_OVERRUN) {
            record->finish_ms = ev->time_ms;
            record->exec_ms = ev->exec_ms;
            record->status = ev->event == LOG_EVT_COMPLETE ? SIM_JOB_COMPLETE :
                             (ev->event == LOG_EVT_OVERRUN ? SIM_JOB_OVERRUN : SIM_JOB_DROPPED);
        }
    }
    if (ev->event == LOG_EVT_MISS) { e->missed = 1u; r->misses++; }
    if (ev->event == LOG_EVT_OVERRUN) { e->missed = 1u; e->overrun = 1u; r->misses++; r->overruns++; }
    if (ev->task_id <= SIM_MAX_TASKS && (ev->event == LOG_EVT_COMPLETE || ev->event == LOG_EVT_OVERRUN ||
         (ev->event == LOG_EVT_MISS && e->job_id == r->current_job_id[ev->task_id])))
        r->task_active[ev->task_id] = 0u;
    if (ev->event == LOG_EVT_PREEMPT) r->preempts++;
}

int sim_event_name(uint8_t event, const char **name)
{
    static const char *names[] = {"RELEASE", "START", "PREEMPT", "COMPLETE", "MISS", "OVERRUN"};
    if (!name || event > LOG_EVT_OVERRUN) return OWL_ERR_PARAM;
    *name = names[event]; return OWL_OK;
}

static int sim_run_impl(sched_policy_t policy, const sim_config_t *cfg,
                        const ads_v2_config_t *v2_cfg, sim_result_t *out)
{
    scheduler_t *s;
    const scheduler_ops_t *ops;
    sim_job_t jobs[SIM_MAX_TASKS];
    uint32_t next_release[SIM_MAX_TASKS], last_release[SIM_MAX_TASKS], t = 0u, next_feedback;
    int i, current = -1;
    uint8_t release_order[SIM_MAX_TASKS];
    if (!cfg || !out || !cfg->tasks || cfg->task_count < 1 || cfg->task_count > (int)SIM_MAX_TASKS ||
        !cfg->duration_ms || !cfg->quantum_ms || !cfg->feedback_window_ms) return OWL_ERR_PARAM;
    memset(out, 0, sizeof(*out)); memset(jobs, 0, sizeof(jobs));
    next_feedback = cfg->feedback_window_ms;
    s = scheduler_create(policy); if (!s) return OWL_ERR_FULL;
    ops = scheduler_get_ops(s);
    if (!ops || ops->init(s, cfg->tasks, cfg->task_count, cfg->params) != OWL_OK) { scheduler_destroy(s); return OWL_ERR_PARAM; }
    if (v2_cfg != NULL && scheduler_set_ads_v2_config(s, v2_cfg) != OWL_OK) { scheduler_destroy(s); return OWL_ERR_PARAM; }
    scheduler_set_event_sink(s, event_sink, out);
    for (i = 0; i < cfg->task_count; ++i) { next_release[i] = 0u; last_release[i] = 0u; release_order[i] = (uint8_t)i; }
    for (i = 1; i < cfg->task_count; ++i) {
        uint8_t key = release_order[i];
        int j = i;
        while (j > 0 && cfg->tasks[release_order[j - 1]].task_id > cfg->tasks[key].task_id) {
            release_order[j] = release_order[j - 1];
            --j;
        }
        release_order[j] = key;
    }
    while (t < cfg->duration_ms) {
        uint32_t delta, budget_left;
        int selected;
        /* Deterministic release ordering at a shared virtual timestamp. */
        for (i = 0; i < cfg->task_count; ++i) {
            int ix = release_order[i];
            if (next_release[ix] == t) {
            ads_task_param_t effective;
            uint32_t lo, span;
            sim_job_t *j = &jobs[ix];
            if (scheduler_get_effective_param(s,cfg->tasks[ix].task_id,&effective)!=OWL_OK) { ops->deinit(s); scheduler_destroy(s); return OWL_ERR_STATE; }
            lo=(uint32_t)(((uint64_t)effective.budget_ms*3u+4u)/5u);
            span=effective.budget_ms-lo+1u;
            ops->on_release(s, cfg->tasks[ix].task_id, t);
            j->active = 1u; j->finished = 0u; j->id = out->jobs + 1u; j->release = t; j->ran = 0u; j->first_start = UINT32_MAX;
            j->demand = lo + (span ? job_rng(cfg->seed, cfg->tasks[ix].task_id, t) % span : 0u);
            out->jobs++;
            last_release[ix]=t;
            next_release[ix] = t + effective.period_ms;
            }
        }
        selected = ops->pick_next(s, t);
        if (selected > 0) {
            int ix = -1;
            for (i = 0; i < cfg->task_count; ++i) if (cfg->tasks[i].task_id == (uint16_t)selected) { ix = i; break; }
            if (ix < 0) { ops->deinit(s); scheduler_destroy(s); return OWL_ERR_STATE; }
            if (jobs[ix].first_start == UINT32_MAX) jobs[ix].first_start = t;
            budget_left = jobs[ix].demand > jobs[ix].ran ? jobs[ix].demand - jobs[ix].ran : 1u;
            delta = cfg->quantum_ms;
            if (delta > budget_left) delta = budget_left;
        } else delta = cfg->duration_ms - t;
        if (next_feedback > t && delta > next_feedback - t) delta = next_feedback - t;
        for (i = 0; i < cfg->task_count; ++i) if (next_release[i] > t && next_release[i] - t < delta) delta = next_release[i] - t;
        if (delta > cfg->duration_ms - t) delta = cfg->duration_ms - t;
        if (!delta) { /* process feedback/release boundary on next iteration */
            if (t == next_feedback) { load_stats_t st; if (scheduler_collect_stats(s, t, &st) == OWL_OK) ops->on_feedback(s, &st); next_feedback += cfg->feedback_window_ms; }
            else if (t >= cfg->duration_ms) break;
            else delta = 1u;
        }
        if (selected > 0) {
            int ix = -1;
            for (i = 0; i < cfg->task_count; ++i) if (cfg->tasks[i].task_id == (uint16_t)selected) { ix = i; break; }
            jobs[ix].ran += delta; out->executed_ms += delta;
            if (jobs[ix].id > 0u && jobs[ix].id <= SIM_MAX_EVENTS) {
                out->job_records[jobs[ix].id - 1u].exec_ms = jobs[ix].ran;
            }
            if (jobs[ix].ran >= jobs[ix].demand) {
                uint32_t done_t = t + delta;
                ops->on_slice_end(s, (uint16_t)selected, delta, done_t);
                ops->on_job_complete(s, (uint16_t)selected, done_t);
                jobs[ix].finished = 1u;
                if (out->event_count && out->events[out->event_count-1u].event == LOG_EVT_COMPLETE &&
                    done_t < cfg->tasks[ix].deadline_ms + jobs[ix].release) {
                    out->completions++; out->response_sum_ms += done_t - jobs[ix].release;
                    if (done_t - jobs[ix].release > out->response_max_ms) out->response_max_ms = done_t - jobs[ix].release;
                    out->wait_sum_ms += jobs[ix].first_start - jobs[ix].release;
                }
                if (out->event_count) { sim_event_t *e=&out->events[out->event_count-1]; if(e->event==LOG_EVT_COMPLETE){e->response_ms=done_t-jobs[ix].release;e->wait_ms=jobs[ix].first_start-jobs[ix].release;} }
            } else {
                ops->on_slice_end(s, (uint16_t)selected, delta, t + delta);
            }
            current = selected;
            (void)current;
        }
        t += delta; out->now_ms = t;
        if (t == next_feedback) {
            load_stats_t st; if (scheduler_collect_stats(s, t, &st) == OWL_OK) ops->on_feedback(s, &st);
            for (i=0;i<cfg->task_count;i++) { ads_task_param_t effective;
                if(scheduler_get_effective_param(s,cfg->tasks[i].task_id,&effective)==OWL_OK) {
                    uint64_t candidate=(uint64_t)last_release[i]+effective.period_ms;
                    next_release[i]=candidate>UINT32_MAX?UINT32_MAX:(uint32_t)candidate;
                    if(next_release[i]<t) next_release[i]=t;
                }
            }
            next_feedback += cfg->feedback_window_ms;
        }
    }
    for (i = 0; i < (int)out->jobs && i < (int)SIM_MAX_EVENTS; ++i) {
        if (out->job_records[i].status == SIM_JOB_PENDING) {
            out->job_records[i].status = SIM_JOB_CENSORED;
            out->censored++;
        }
    }
    { load_stats_t st; if (scheduler_collect_stats(s, t, &st) == OWL_OK) out->context_switches = st.context_switches; }
    ops->deinit(s); scheduler_destroy(s); return out->overflow ? OWL_ERR_FULL : OWL_OK;
}

int sim_run(sched_policy_t policy, const sim_config_t *cfg, sim_result_t *out)
{
    return sim_run_impl(policy, cfg, NULL, out);
}

int sim_run_ads_v2(const sim_config_t *cfg, const ads_v2_config_t *v2_cfg, sim_result_t *out)
{
    return sim_run_impl(SCHED_ADS, cfg, v2_cfg, out);
}

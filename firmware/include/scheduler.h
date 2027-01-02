/**
 * @file scheduler.h
 * @brief ADS scheduler public contract (M2-1A, interface v0.4).
 */
#ifndef SCHEDULER_H
#define SCHEDULER_H

#include <stdint.h>
#include <stddef.h>
#include "thermo_owl.h"
#include "task.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    SCHED_FIFO = 0,
    SCHED_FIXED_PRIO,
    SCHED_EDF,
    SCHED_ADS
} sched_policy_t;

/*
 * Capacity (Q2 confirmed): single instance <= 2048 B, SCHED_MAX_INSTANCES = 4,
 * four-instance metadata total <= 8192 B; limits must not be reduced to bypass.
 */
#define SCHED_MAX_TASKS     16u
#define SCHED_MAX_INSTANCES 4u

/* Optional ADS v2 enhancement flags (0 preserves legacy M2-1C behavior). */
#define ADS_FLAG_MEASURED_UTIL   (1u << 0)
#define ADS_FLAG_ELASTIC_GRADED  (1u << 1)
#define ADS_FLAG_EDF_VD          (1u << 2)
#define ADS_FLAG_ENHANCED_ALL    (ADS_FLAG_MEASURED_UTIL | ADS_FLAG_ELASTIC_GRADED | ADS_FLAG_EDF_VD)

typedef struct {
    uint16_t task_id;
    uint32_t period_ms;
    uint32_t deadline_ms;
    uint32_t budget_ms;
    int priority;
    criticality_t criticality;
} ads_task_param_t;

typedef struct {
    uint32_t quantum_ms;
    uint32_t feedback_window_ms;
    uint16_t alpha_pct;
    uint16_t beta_pct;
    uint16_t miss_th_pm;
    uint16_t recover_th_pm;
    uint16_t recover_miss_th_pm;
    uint16_t queue_th;
    uint8_t recover_windows;
    uint16_t recover_step_pct;
    uint32_t budget_min_ms; /* Default 0 (Q1 confirmed): formal default, no budget floor;
                               no other default value allowed. */
    uint32_t period_max_ms; /* Default 0 (Q1 confirmed): formal default, no period ceiling;
                               no other default value allowed. */
} ads_params_t;

typedef struct {
    uint8_t flags;              /* Bitmask of ADS_FLAG_* (0 = legacy M2-1C behavior) */
    uint8_t ewma_alpha_pct;     /* Busy-ratio EWMA weight in [1, 100]; 0 -> default 25 */
    uint16_t vd_scale_pct;      /* EDF-VD virtual deadline % for CRIT_HIGH in [50, 99]; 0 -> default 75 */
    uint16_t severe_miss_th_pm; /* Severe miss threshold per-mille in [0, 1000]; 0 -> default 200 */
} ads_v2_config_t;

typedef struct {
    uint32_t now_ms;
    uint32_t window_ms;
    uint32_t utilization_pm;
    uint32_t total_jobs;
    uint32_t completed_jobs;
    uint32_t miss_jobs;
    uint32_t overrun_jobs;
    uint32_t dropped_jobs;
    uint32_t miss_rate_pm;
    uint32_t overrun_rate_pm;
    uint32_t ready_q_len;
    uint32_t avg_ready_q_x100;
    uint32_t context_switches;
    uint32_t measured_util_pm; /* Window busy-ratio estimate (exec_ms * 1000 / window_ms): simulated CPU busy ratio in sim, callback wall-clock estimate in bridge. */
    uint32_t high_miss_jobs;   /* Window CRIT_HIGH miss + overrun count */
} load_stats_t;

typedef struct scheduler scheduler_t;

/*
 * Synchronous exactly-once delivery while subscribed. NULL means unsubscribed;
 * events are not replayed. Event pointer is callback-lifetime only.
 * Never re-enter scheduler APIs/ops from the callback; do not block or perform
 * I/O/allocation. PREEMPT is a logical scheduling event only; real execution
 * must never claim function-level preemption.
 */
typedef void (*sched_event_sink_t)(void *user, const exec_log_t *ev);

typedef struct {
    const char *name;
    int (*init)(scheduler_t *s, const ads_task_param_t *tasks, int n,
                const ads_params_t *cfg);
    void (*on_release)(scheduler_t *s, uint16_t task_id, uint32_t release_ms);
    int (*pick_next)(scheduler_t *s, uint32_t now_ms);
    void (*on_slice_end)(scheduler_t *s, uint16_t task_id, uint32_t slice_ms,
                         uint32_t now_ms);
    void (*on_job_complete)(scheduler_t *s, uint16_t task_id, uint32_t now_ms);
    void (*on_feedback)(scheduler_t *s, const load_stats_t *stats);
    void (*deinit)(scheduler_t *s);
} scheduler_ops_t;

/*
 * Call order: create -> ops->init -> ops callbacks / collect_stats /
 * get_effective_param / set_event_sink -> ops->deinit -> destroy.
 * The scheduler core is single-threaded and not thread-safe; callers must
 * serialize all calls. Events are delivered synchronously in the caller's
 * context (see sched_event_sink_t). ops->on_feedback ends the current window:
 * window counters and ready-queue samples are cleared afterwards while
 * context_switches remains cumulative from init. load_stats_t follows the
 * statistics definitions in M2_ADS design section 5.5.
 */
scheduler_t *scheduler_create(sched_policy_t policy);
void scheduler_destroy(scheduler_t *s);
const scheduler_ops_t *scheduler_get_ops(scheduler_t *s);
int scheduler_collect_stats(scheduler_t *s, uint32_t now_ms, load_stats_t *out);
int scheduler_get_effective_param(scheduler_t *s, uint16_t task_id,
                                  ads_task_param_t *out);
int scheduler_set_event_sink(scheduler_t *s, sched_event_sink_t sink, void *user);
void ads_v2_config_init_default(ads_v2_config_t *out);
/* Configure optional ADS v2 behavior after ops->init() and before first on_release(); late calls return OWL_ERR_STATE. */
int scheduler_set_ads_v2_config(scheduler_t *s, const ads_v2_config_t *cfg);
int scheduler_abort_job(scheduler_t *s, uint16_t task_id, uint32_t now_ms);

#ifdef __cplusplus
}
#endif
#endif

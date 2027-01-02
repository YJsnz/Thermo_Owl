#ifndef SCHED_INTERNAL_H
#define SCHED_INTERNAL_H
#include <stdint.h>
#include "scheduler.h"
#include "ads_types.h"

#define SCHED_IMPL_MAX_BYTES 2048u
#define SCHED_METADATA_BUDGET_BYTES 8192u

typedef struct sched_impl sched_impl_t;
typedef int (*sched_heap_cmp_t)(const sched_impl_t *impl, uint8_t lhs, uint8_t rhs);

struct sched_impl {
    sched_policy_t policy;
    uint8_t initialized;
    uint8_t task_count;
    /* ADS recovery state (M2-1C): consecutive low-load window count
       (saturated at cfg.recover_windows, 0 = reset) and recovery flag. */
    uint8_t ads_recover_count;
    uint8_t ads_in_recovery;
    uint8_t ads_hi_mode;
    uint8_t ewma_initialized;
    const scheduler_ops_t *ops;
    ads_params_t cfg;
    ads_v2_config_t v2_cfg;
    ads_task_param_t initial[SCHED_MAX_TASKS];
    ads_task_param_t effective[SCHED_MAX_TASKS];
    uint8_t suppressed[SCHED_MAX_TASKS];
    job_t jobs[SCHED_MAX_TASKS];
    uint8_t heap[SCHED_MAX_TASKS];
    int8_t heap_pos[SCHED_MAX_TASKS];
    uint8_t heap_size;
    uint8_t reserved1[3];
    int last_running_task;
    uint32_t next_job_id;
    sched_heap_cmp_t strategy_cmp;
    uint32_t window_start_ms;
    uint32_t window_total_jobs;
    uint32_t window_completed_jobs;
    uint32_t window_miss_jobs;
    uint32_t window_overrun_jobs;
    uint32_t window_dropped_jobs;
    uint32_t window_suppressed_jobs;
    uint32_t window_exec_ms;
    uint32_t window_high_miss_jobs;
    uint32_t ewma_util_pm;
    uint64_t ready_q_len_acc;
    uint32_t ready_q_samples;
    uint32_t context_switches;
    sched_event_sink_t event_sink;
    void *event_user;
};

struct scheduler {
    uint8_t in_use;
    uint8_t reserved[3];
    sched_impl_t impl;
};

_Static_assert(sizeof(sched_impl_t) <= SCHED_IMPL_MAX_BYTES,
               "sched_impl_t exceeds 2048 B per-instance budget");
_Static_assert(sizeof(sched_impl_t) * SCHED_MAX_INSTANCES <= SCHED_METADATA_BUDGET_BYTES,
               "scheduler metadata exceeds 8192 B total budget");

extern const scheduler_ops_t *sched_ops_for_policy(sched_policy_t policy);
sched_impl_t *sched_impl_from_public(scheduler_t *s);
const sched_impl_t *sched_impl_from_public_const(const scheduler_t *s);
int sched_find_task_index(const sched_impl_t *impl, uint16_t task_id);
int sched_heap_less_default(const sched_impl_t *impl, uint8_t lhs, uint8_t rhs);
int sched_heap_push(sched_impl_t *impl, uint8_t job_index);
int sched_heap_pop(sched_impl_t *impl, uint8_t *job_index);
int sched_heap_remove(sched_impl_t *impl, uint8_t job_index);
void sched_heap_rebuild(sched_impl_t *impl);
void sched_heap_clear(sched_impl_t *impl);
void sched_emit_event(sched_impl_t *impl, uint32_t time_ms, uint16_t task_id,
                      log_event_t event, uint32_t executed_ms,
                      uint32_t deadline_ms, uint32_t budget_ms);
int sched_common_init(scheduler_t *s, const ads_task_param_t *tasks, int n,
                      const ads_params_t *cfg);
void sched_common_deinit(scheduler_t *s);
void sched_common_feedback(scheduler_t *s, const load_stats_t *stats);
void sched_common_on_release(scheduler_t *s, uint16_t task_id, uint32_t release_ms);
int sched_common_pick_next(scheduler_t *s, uint32_t now_ms);
void sched_common_on_slice_end(scheduler_t *s, uint16_t task_id,
                               uint32_t slice_ms, uint32_t now_ms);
void sched_common_on_job_complete(scheduler_t *s, uint16_t task_id, uint32_t now_ms);
void sched_common_sample_ready_q(sched_impl_t *impl);
void ads_enter_hi_mode(sched_impl_t *impl, uint32_t now_ms);
extern const scheduler_ops_t sched_fifo_ops;
extern const scheduler_ops_t sched_fp_ops;
extern const scheduler_ops_t sched_edf_ops;
extern const scheduler_ops_t sched_ads_ops;
#endif

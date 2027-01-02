#ifndef THERMO_OWL_SIM_CORE_H
#define THERMO_OWL_SIM_CORE_H

#include <stddef.h>
#include <stdint.h>
#include "scheduler.h"

#define SIM_MAX_EVENTS 50000u
#define SIM_MAX_TASKS SCHED_MAX_TASKS

typedef struct {
    uint32_t duration_ms;
    uint32_t quantum_ms;
    uint32_t feedback_window_ms;
    uint32_t seed;
    const ads_task_param_t *tasks;
    int task_count;
    const ads_params_t *params;
} sim_config_t;

typedef struct {
    uint32_t time_ms;
    uint32_t job_id;
    uint16_t task_id;
    uint8_t event;
    uint8_t missed;
    uint8_t overrun;
    uint32_t exec_ms;
    uint32_t response_ms;
    uint32_t wait_ms;
    uint32_t release_ms;
    uint32_t deadline_ms;
    uint32_t budget_ms;
} sim_event_t;

typedef enum {
    SIM_JOB_PENDING = 0,
    SIM_JOB_COMPLETE = 1,
    SIM_JOB_DROPPED = 2,
    SIM_JOB_OVERRUN = 3,
    SIM_JOB_CENSORED = 4
} sim_job_status_t;

typedef struct {
    uint32_t id;
    uint16_t task_id;
    uint8_t started;
    uint8_t status;
    uint32_t release_ms;
    uint32_t deadline_ms;
    uint32_t budget_ms;
    uint32_t start_ms;
    uint32_t finish_ms;
    uint32_t exec_ms;
} sim_job_record_t;

typedef struct {
    uint32_t now_ms;
    uint32_t jobs;
    uint32_t completions;
    uint32_t misses;
    uint32_t overruns;
    uint32_t censored;
    uint32_t preempts;
    uint32_t context_switches;
    uint64_t executed_ms;
    uint64_t response_sum_ms;
    uint64_t wait_sum_ms;
    uint32_t response_max_ms;
    sim_event_t events[SIM_MAX_EVENTS];
    sim_job_record_t job_records[SIM_MAX_EVENTS];
    size_t event_count;
    uint32_t next_job_id;
    uint32_t current_job_id[SIM_MAX_TASKS + 1u];
    uint32_t previous_job_id[SIM_MAX_TASKS + 1u];
    uint8_t task_active[SIM_MAX_TASKS + 1u];
    uint32_t start_events;
    uint8_t overflow;
} sim_result_t;

int sim_run(sched_policy_t policy, const sim_config_t *cfg, sim_result_t *out);
int sim_run_ads_v2(const sim_config_t *cfg, const ads_v2_config_t *v2_cfg, sim_result_t *out);
int sim_event_name(uint8_t event, const char **name);
void sim_record_first_start(sim_job_record_t *record, uint32_t time_ms);

#endif

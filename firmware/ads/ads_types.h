#ifndef ADS_TYPES_H
#define ADS_TYPES_H
#include <stdint.h>
#include "scheduler.h"

typedef enum {
    JOB_STATE_FREE = 0,
    JOB_STATE_READY,
    JOB_STATE_RUNNING,
    JOB_STATE_DONE,
    JOB_STATE_DROPPED,
    JOB_STATE_OVERRUN
} job_state_t;

typedef struct {
    uint32_t job_id;
    uint16_t task_id;
    int priority;
    criticality_t criticality;
    uint32_t release_ms;
    uint32_t deadline_ms;
    uint32_t vdeadline_ms;
    uint32_t budget_ms;
    uint32_t executed_ms;
    job_state_t state;
} job_t;
#endif

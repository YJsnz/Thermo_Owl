/**
 * @file    ads_bridge.h
 * @brief   线程安全 ADS 桥接层：通过 task_sched_ops_t 把真 9 线程 Runtime 接入 ADS 核心。
 */
#ifndef ADS_BRIDGE_H
#define ADS_BRIDGE_H

#include "thermo_owl.h"
#include "scheduler.h"
#include "task_manager.h"
#include "osal.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    uint32_t admitted;
    uint32_t rejected;
    uint32_t completed;
    uint32_t feedback_windows;
    uint32_t overruns;
    uint32_t misses;
} ads_bridge_diag_t;

typedef struct {
    uint8_t initialized;
    sched_policy_t policy;
    scheduler_t *sched;
    const scheduler_ops_t *ops;
    osal_mutex_t *lock;
    ads_params_t cfg;
    uint32_t next_feedback_ms;
    uint8_t last_release_dropped;
    ads_bridge_diag_t diag;
    task_sched_ops_t task_ops;
} ads_bridge_t;

int ads_bridge_init(ads_bridge_t *b, sched_policy_t policy,
                    const ads_task_param_t *tasks, int task_count,
                    const ads_params_t *params);
void ads_bridge_deinit(ads_bridge_t *b);
const task_sched_ops_t *ads_bridge_ops(const ads_bridge_t *b);
int ads_bridge_get_stats(ads_bridge_t *b, load_stats_t *out);
int ads_bridge_get_diag(ads_bridge_t *b, ads_bridge_diag_t *out);
int ads_bridge_get_effective_period(ads_bridge_t *b, uint16_t task_id,
                                    uint32_t *period_ms_out);

#ifdef __cplusplus
}
#endif
#endif /* ADS_BRIDGE_H */

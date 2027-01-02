/**
 * @file    ads_bridge.h
 * @brief   线程安全 ADS 桥接层：通过 task_sched_ops_t 将多任务执行许可与 ADS 核心选择结果对齐。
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
    uint32_t admitted;         /* 经 pick_next() 选中并下发执行许可的次数 */
    uint32_t rejected;         /* release 被核心拒收/丢弃的次数 */
    uint32_t callbacks_done;   /* 真实任务回调结束次数（含超预算/违约） */
    uint32_t completed;        /* 核心发出 LOG_EVT_COMPLETE 的正常完成次数 */
    uint32_t feedback_windows; /* 已结算反馈窗口数 */
    uint32_t overruns;         /* 累计超预算事件数 */
    uint32_t misses;           /* 累计截止违约事件数 */
    uint32_t expired_waiters;  /* 等待许可期间被核心丢弃并唤醒否决的次数 */
    uint32_t permit_send_failures; /* 许可队列发送失败次数（将由重试/有界等待兜底） */
    uint32_t permit_recv_failures; /* 许可队列接收异常次数 */
} ads_bridge_diag_t;

typedef struct {
    uint8_t initialized;
    uint8_t stopping;
    uint8_t active_running;
    uint8_t in_release;
    uint8_t last_release_dropped;
    uint8_t has_last_window;
    sched_policy_t policy;
    uint16_t active_task_id;
    uint16_t release_task_id;
    int task_count;
    uint16_t task_ids[SCHED_MAX_TASKS];
    osal_queue_t *permit_q[SCHED_MAX_TASKS];
    uint8_t waiting[SCHED_MAX_TASKS];
    uint8_t pending_reject[SCHED_MAX_TASKS];
    uint8_t pending_go[SCHED_MAX_TASKS];
    scheduler_t *sched;
    const scheduler_ops_t *ops;
    osal_mutex_t *lock;
    ads_params_t cfg;
    uint32_t next_feedback_ms;
    load_stats_t last_window;
    ads_bridge_diag_t diag;
    task_sched_ops_t task_ops;
} ads_bridge_t;

int ads_bridge_init(ads_bridge_t *b, sched_policy_t policy,
                    const ads_task_param_t *tasks, int task_count,
                    const ads_params_t *params);
/* 置位 stopping 并唤醒所有等待执行许可的任务，应在 task_stop_all 之前调用。 */
void ads_bridge_shutdown(ads_bridge_t *b);
void ads_bridge_deinit(ads_bridge_t *b);
const task_sched_ops_t *ads_bridge_ops(const ads_bridge_t *b);
int ads_bridge_get_stats(ads_bridge_t *b, load_stats_t *out);
int ads_bridge_get_diag(ads_bridge_t *b, ads_bridge_diag_t *out);
int ads_bridge_get_last_window(ads_bridge_t *b, load_stats_t *out, uint8_t *has_out);
int ads_bridge_get_effective_period(ads_bridge_t *b, uint16_t task_id,
                                    uint32_t *period_ms_out);

#ifdef __cplusplus
}
#endif
#endif /* ADS_BRIDGE_H */

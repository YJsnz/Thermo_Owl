/**
 * @file    task_manager.h
 * @brief   Runtime 任务管理器：任务注册 / 启动 / 安全停止 / 状态查询 / 注销。
 *
 * 依赖约束：
 *   - 仅通过 osal.h 使用线程/时间/互斥量，不直接调用任何平台 API（无 <windows.h>、无 pthread）。
 *   - 与 ADS 解耦：通过 task_sched_ops_t 预留外部调度器接管“释放/完成”的接口；
 *     M1 不注册时，周期任务按自身周期直接执行。
 */
#ifndef TASK_MANAGER_H
#define TASK_MANAGER_H

#include "thermo_owl.h"
#include "task.h"

/*
 * 外部调度器（未来 ADS）预留接口。
 * 任务管理器在每次周期释放时通过 on_task_ready 征求放行许可，执行后回调 on_task_done。
 * M1 未注册调度器时，视为立即放行。
 */
typedef struct {
    const char *name;
    int      (*on_task_ready)(uint16_t task_id, void *ctx);              /* 返回 OWL_OK 放行本次执行 */
    void     (*on_task_done) (uint16_t task_id, uint32_t exec_ms, void *ctx);
    void *ctx;
    uint32_t (*get_period_ms)(uint16_t task_id, void *ctx);              /* 可选：放在 ctx 之后以保持 M1 四元素位置初始化兼容；0 或 NULL 回退 desc.period_ms */
} task_sched_ops_t;

/*
 * 终态语义约定（实现与测试共同遵守）：
 *   - TASK_STATE_DONE    ：一次性任务(period_ms==0)自然执行完毕；task_stop 不覆盖该状态，
 *                          只回收残留线程句柄并返回 OWL_OK。
 *   - TASK_STATE_STOPPED ：周期任务被停止，或一次性任务执行期间收到停止请求。
 *   - TASK_STATE_ERROR   ：创建/启动失败，或停止时 join 超时。
 *   DONE / STOPPED / ERROR / CREATED 状态均可通过 task_start 重新启动：
 *   启动前回收旧线程句柄并重置运行统计。
 */

/* 生命周期 */
int task_manager_init(void);      /* 创建内部互斥量并重置任务表；可重复调用（幂等） */
int task_manager_deinit(void);    /* 停止并注销所有任务，释放内部资源 */

/* 注册 / 注销。task_register 成功返回分配的任务 ID(>=1)，失败返回负错误码。 */
int task_register(const task_desc_t *desc);
int task_unregister(const char *name);

/* 启动 / 停止（按名称）。task_stop 语义：请求安全停止并等待线程自然退出。 */
int task_start(const char *name);
int task_start_all(void);         /* 返回成功启动的任务数(>=0) */
int task_stop(const char *name);
int task_stop_all(void);          /* 返回成功停止的任务数(>=0) */

/* 查询（按名称） */
int task_get_state(const char *name, task_state_t *state);
int task_query_status(const char *name, task_status_t *status);
int task_count(void);             /* 返回当前已注册任务数(>=0) */

/* 预留：绑定外部调度器（ADS）。传 NULL 解除绑定；约定在任务启动前设置。 */
int task_manager_set_scheduler(const task_sched_ops_t *ops);

#endif /* TASK_MANAGER_H */

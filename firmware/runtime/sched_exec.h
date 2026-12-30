/**
 * @file    sched_exec.h
 * @brief   M2 第二批真实执行层：独立执行线程按 scheduler_ops_t 驱动调度核心。
 *
 * 范围与边界（docs/M2_ADS技术架构设计.md §8）：
 *   - 只做调度核心的真实驱动：产生释放时刻、调用 ops、按 pick_next 的结论调用
 *     任务入口、以 osal_time_now_ms() 计量耗时并回填统计；不实现任何调度策略。
 *   - 作业参数来自调用方传入的 ads_task_param_t[]（ADS 自有静态配置表）；
 *     任务入口/arg/stack_bytes 来自 task_config_get()，测试可通过 entries 覆盖表注入。
 *   - 整函数不可抢占：entry(arg) 一旦开始必须完整返回；真实路径永不产生 PREEMPT 事件，
 *     分片长度仅为墙钟耗时计量增量（exec_ms 可大于 quantum_ms）。
 *   - 不依赖动态内存；线程经 OSAL 创建与 join 回收，不调用 TerminateThread。
 *
 * 调用顺序（调用方串行调用；调度核心非线程安全，全部接口不做内部加锁）：
 *   sched_exec_create -> sched_exec_init -> sched_exec_start -> sched_exec_stop
 *       -> sched_exec_deinit -> sched_exec_destroy
 *   - init 校验失败返回错误且不创建线程，失败后实例保持未初始化、可重新 init；
 *   - stop 仅设置停止标志，由执行线程在作业之间响应，正在执行的 entry 不被打断；
 *     超时返回 OWL_ERR_TIMEOUT 且实例仍处于运行态，可再次 stop；
 *   - 运行中不得调用 init/deinit/collect_stats/get_diag，须先 stop；
 *   - destroy 前必须已完成 stop + deinit；运行中 destroy 不释放实例（保持 in_use）。
 *
 * 事件 sink：
 *   - cfg->sink 在线程启动前注册到核心（核心 init 成功后调用 scheduler_set_event_sink）；
 *   - sink 在执行线程上下文同步、恰好一次交付；回调期间不得调用调度器或执行层接口，
 *     只允许拷贝 exec_log_t 的值；
 *   - 事件类型为 RELEASE/START/COMPLETE/MISS/OVERRUN，永不产生 PREEMPT。
 *
 * 时间与释放：
 *   - 以 start 时刻的 osal_time_now_ms() 为基准，next_release[i] = base + start_ms；
 *   - 释放落后超过一个周期时逐周期调用 on_release 补齐（不跳周期），每轮最多补
 *     SCHED_EXEC_CATCHUP_BATCH 个周期，余下在后续轮次继续补齐；
 *   - 反馈窗口边界从 base + feedback_window_ms 起每窗口一次 collect_stats + on_feedback；
 *     entry 跨过多个窗口时在返回时刻采样一次并把边界推进到当前时刻之后。
 */
#ifndef SCHED_EXEC_H
#define SCHED_EXEC_H

#include "scheduler.h"
#include "task.h"
#include "thermo_owl.h"

#ifdef __cplusplus
extern "C" {
#endif

/* 执行层静态实例池上限（与调度核心实例池一致） */
#define SCHED_EXEC_MAX_INSTANCES 4u

/* 入口覆盖未给出栈大小时使用的默认线程栈字节数 */
#define SCHED_EXEC_DEFAULT_STACK_BYTES 4096u

typedef struct sched_exec sched_exec_t;

/*
 * 测试/集成注入的入口覆盖项（仅测试使用）。
 * 匹配 task_id 时覆盖 task_config_get() 的 entry/arg/stack_bytes；
 * 未匹配的任务仍走 task_config_get() 生产路径。entry 为 NULL 表示配置非法。
 */
typedef struct {
    uint16_t task_id;
    task_entry_t entry;
    void *arg;
    size_t stack_bytes;   /* 0 表示使用 SCHED_EXEC_DEFAULT_STACK_BYTES */
} sched_exec_entry_t;

typedef struct {
    sched_policy_t policy;
    const ads_task_param_t *tasks;     /* 任务参数表，共 task_count 项 */
    int task_count;                    /* 1..SCHED_MAX_TASKS */
    const ads_params_t *params;        /* NULL 时使用设计 §5.2 默认参数 */
    uint32_t start_ms;                 /* 相对启动时刻的首次释放偏移（默认 0） */
    const sched_exec_entry_t *entries; /* 可选入口覆盖表；NULL 走 task_config_get */
    int entry_count;                   /* 覆盖表项数，>= 0；entries 为 NULL 时必须为 0 */
    sched_event_sink_t sink;           /* 可选事件 sink，在线程启动前注册 */
    void *sink_user;
} sched_exec_cfg_t;

/* 执行层诊断计数（仅未运行时查询；每次 start 时清零） */
typedef struct {
    uint32_t feedback_windows;  /* scheduler_collect_stats + on_feedback 调用次数 */
    uint32_t release_calls;     /* ops->on_release 调用次数（含逐周期补齐） */
    uint32_t entry_runs;        /* 任务入口实际执行次数 */
    uint32_t slice_records;     /* on_slice_end 记账次数 */
} sched_exec_diag_t;

/* 从静态池取一个执行层实例；池满返回 NULL。使用前须 init。 */
sched_exec_t *sched_exec_create(void);
/* 归还实例（必须先 stop + deinit）；NULL、未使用或仍在运行的实例不被释放。 */
void sched_exec_destroy(sched_exec_t *e);

/*
 * 校验并初始化：策略合法、任务数 1..SCHED_MAX_TASKS、入口存在、核心参数合法。
 * 成功返回 OWL_OK；参数非法返回 OWL_ERR_PARAM；已初始化返回 OWL_ERR_STATE；
 * 核心实例池满返回 OWL_ERR_FULL。不创建线程。
 */
int sched_exec_init(sched_exec_t *e, const sched_exec_cfg_t *cfg);

/*
 * 创建并启动独立执行线程。成功返回 OWL_OK；
 * 未初始化运行状态非法返回 OWL_ERR_STATE；重复启动返回 OWL_ERR_STATE；
 * OSAL 线程创建失败返回 OWL_ERR_NOMEM。
 */
int sched_exec_start(sched_exec_t *e);

/*
 * 请求停止并等待执行线程结束（join）。成功回收返回 OWL_OK；
 * 超时返回 OWL_ERR_TIMEOUT（实例仍运行，可再次调用）；未运行返回 OWL_ERR_STATE。
 */
int sched_exec_stop(sched_exec_t *e, uint32_t timeout_ms);

/* 去初始化：要求线程已停止；释放调度核心实例。未停止返回 OWL_ERR_STATE。 */
int sched_exec_deinit(sched_exec_t *e);

/* 返回 1 表示执行线程当前在运行；否则返回 0（NULL 安全）。 */
int sched_exec_is_running(const sched_exec_t *e);

/* 读取诊断计数；仅未运行时允许（运行中或未初始化返回 OWL_ERR_STATE）。 */
int sched_exec_get_diag(const sched_exec_t *e, sched_exec_diag_t *out);

/* 读取核心统计；仅未运行时允许（运行中返回 OWL_ERR_STATE）。 */
int sched_exec_collect_stats(sched_exec_t *e, uint32_t now_ms, load_stats_t *out);

#ifdef __cplusplus
}
#endif
#endif /* SCHED_EXEC_H */

/**
 * @file    task_runtime.h
 * @brief   九个系统任务的依赖关系管理与依赖感知启停编排（M1 第二批）。
 *
 * 依赖语义（唯一约定）：
 *   - “A 依赖 B”表示 B 必须先成功启动，A 才能启动。
 *   - 该依赖仅用于 Runtime 生命周期顺序管理（启动顺序、停止顺序、回滚顺序），
 *     不表示 A 等待 B 执行完成；本批不实现消息队列、数据等待或业务数据同步。
 *
 * 依赖约束：
 *   - 仅依赖 include/（thermo_owl.h / task.h）、task_config 与 task_manager，
 *     不依赖平台 API、不依赖 ads/。
 *   - 依赖表与任务 ID 使用 task.h 的统一 task_id_t（1..9）。
 *   - 依赖表为静态位图，无动态分配；应在启动/停止前配置。
 */
#ifndef TASK_RUNTIME_H
#define TASK_RUNTIME_H

#include "thermo_owl.h"
#include "task.h"

/* 启动结果（失败记录 + 回滚统计） */
typedef struct {
    int started;       /* 本次成功启动的任务数 */
    int failed_id;     /* 首个失败任务 ID（0 表示无失败） */
    int error;         /* 首个失败错误码（0 表示无失败） */
    int rolled_back;   /* 失败回滚时成功停止的任务数（仅本次启动的任务） */
} task_runtime_start_result_t;

/* 停止结果 */
typedef struct {
    int stopped;       /* 成功停止的任务数 */
    int failed_id;     /* 首个失败任务 ID（0 表示无失败） */
    int error;         /* 首个失败错误码（0 表示无失败） */
} task_runtime_stop_result_t;

/*
 * 测试/观测专用事件（默认不启用）。
 * 仅在通过 task_runtime_set_event_hook 注册回调后，于调用 start_all / stop_all
 * 的同一线程上下文中同步回调；未注册时对正常 Runtime 行为无影响。
 */
typedef enum {
    TASK_RUNTIME_EVT_START_BEGIN = 0,  /* 即将尝试启动该任务 */
    TASK_RUNTIME_EVT_START_OK,         /* task_start 成功 */
    TASK_RUNTIME_EVT_START_FAIL,       /* 尝试启动失败（依赖不满足/注入失败/task_start 失败） */
    TASK_RUNTIME_EVT_ROLLBACK_BEGIN,   /* 回滚：即将停止本次已启动的任务 */
    TASK_RUNTIME_EVT_ROLLBACK_OK,      /* 回滚：task_stop 成功 */
    TASK_RUNTIME_EVT_STOP_BEGIN,       /* stop_all：即将停止该任务 */
    TASK_RUNTIME_EVT_STOP_OK           /* stop_all：task_stop 成功 */
} task_runtime_event_t;

typedef void (*task_runtime_event_hook_t)(task_runtime_event_t event,
                                           task_id_t task_id,
                                           void *ctx);

/* ---------------- 依赖表 ---------------- */

int task_runtime_deps_reset(void);                         /* 清空依赖表 */
int task_runtime_deps_load_default(void);                  /* 载入九任务默认依赖表 */
int task_runtime_dep_add(task_id_t task, task_id_t depends_on); /* task 依赖 depends_on */
int task_runtime_deps_validate(void);                      /* 完整性 + 环检测；OK / ERR_DEP / ERR_CYCLE */
int task_runtime_dep_check(task_id_t task);                /* 运行时依赖满足检查（依赖须已启动/活跃） */
int task_runtime_topo_order(task_id_t *order, int max);    /* 输出已注册任务拓扑顺序；返回数量或负错误码 */

/*
 * 按依赖拓扑顺序启动已注册的配置任务：
 *   - 已处于活跃状态（READY/RUNNING/BLOCKED/SUSPENDED）的任务跳过，不重复启动、不回滚；
 *   - 启动失败时记录 failed_id/error，并仅按本次启动顺序的逆序回滚本次启动的任务；
 *     原本已经运行的任务不会停止；
 *   - out 可为 NULL；全部成功返回 OWL_OK，否则返回首个错误码。
 */
int task_runtime_start_all(task_runtime_start_result_t *out);

/*
 * 按依赖拓扑的逆序停止已注册的活跃任务（out 可为 NULL）。
 * 某个任务停止失败时继续停止其余任务，最后返回首个错误码。
 */
int task_runtime_stop_all(task_runtime_stop_result_t *out);

/* ---------------- 测试专用钩子（默认 NULL，不影响正常 Runtime） ---------------- */

/* 启动故障注入：对即将 task_start 的任务调用；返回非 OWL_OK 视为该任务启动失败 */
void task_runtime_set_fault_hook(int (*hook)(task_id_t task, void *ctx), void *ctx);

/* 事件记录钩子：记录实际启动/停止/回滚事件及任务 ID；传 NULL 关闭 */
void task_runtime_set_event_hook(task_runtime_event_hook_t hook, void *ctx);

#endif /* TASK_RUNTIME_H */

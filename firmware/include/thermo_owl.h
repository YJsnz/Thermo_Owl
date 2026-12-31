/**
 * @file    thermo_owl.h
 * @brief   Thermo_Owl 公共基础类型、版本与错误码。
 *
 * 本文件不包含任何平台相关定义，可被 app / runtime / ads / platform 共同包含。
 * 完整接口契约见 docs/接口规范.md。
 */
#ifndef THERMO_OWL_H
#define THERMO_OWL_H

#include <stdint.h>
#include <stddef.h>

/* ---- 版本 ---- */
#define THERMO_OWL_VERSION_MAJOR 0
#define THERMO_OWL_VERSION_MINOR 1
#define THERMO_OWL_VERSION_PATCH 0
#define THERMO_OWL_VERSION_STR   "0.1.0"

/* ---- 容量上限（静态分配，适配资源受限系统）---- */
#define MAX_TASKS 16
#define MAX_NAME  16

/* ---- 错误码（所有接口返回 int：0 成功，负值失败）---- */
#define OWL_OK           0
#define OWL_ERR_PARAM   (-1)
#define OWL_ERR_FULL    (-2)
#define OWL_ERR_EMPTY   (-3)
#define OWL_ERR_TIMEOUT (-4)
#define OWL_ERR_NOMEM   (-5)
#define OWL_ERR_STATE   (-6)
#define OWL_ERR_NOTIMPL (-7)
#define OWL_ERR_DEP     (-8)   /* 任务依赖缺失或不满足（M1 第二批） */
#define OWL_ERR_CYCLE   (-9)   /* 任务依赖存在循环（M1 第二批） */

/* ---- 任务状态 ---- */
typedef enum {
    TASK_STATE_CREATED = 0,   /* 已注册，未启动 */
    TASK_STATE_READY,         /* 已启动，等待运行 */
    TASK_STATE_RUNNING,       /* 运行中 */
    TASK_STATE_BLOCKED,       /* 阻塞（等队列/锁/事件） */
    TASK_STATE_SUSPENDED,     /* 挂起 */
    TASK_STATE_STOPPING,      /* 停止中（已请求停止，等待线程退出） */
    TASK_STATE_STOPPED,       /* 已停止（周期任务停止，或一次性任务执行中被请求停止） */
    TASK_STATE_DONE,          /* 一次性任务自然完成（task_stop 不覆盖此状态） */
    TASK_STATE_ERROR          /* 出错 */
} task_state_t;

/* ---- 任务关键度（ADS 过载保护分级）---- */
typedef enum { CRIT_LOW = 0, CRIT_MID = 1, CRIT_HIGH = 2 } criticality_t;

/* ---- 日志等级 ---- */
typedef enum {
    OWL_LOG_DEBUG = 0,
    OWL_LOG_INFO,
    OWL_LOG_WARN,
    OWL_LOG_ERROR
} owl_log_level_t;

#endif /* THERMO_OWL_H */

/**
 * @file    task.h
 * @brief   任务模型：任务描述、任务状态查询结构、执行日志类型。
 *
 * 纯数据契约，与 OSAL/平台无关；供 task_manager、业务任务与未来 ADS 调度器共用。
 */
#ifndef TASK_H
#define TASK_H

#include "thermo_owl.h"

/*
 * 九个系统任务的统一编号。
 * 与 task_config 配置表、task_runtime 默认依赖表、实验配置
 * experiments/configs/task_set_s2_medium.json 的 task_id 保持同一套编号。
 */
typedef enum {
    TASK_ID_NONE = 0,
    TASK_ID_SENSOR = 1,      /* SensorTask */
    TASK_ID_ALGORITHM = 2,   /* AlgorithmTask */
    TASK_ID_GIMBAL = 3,      /* GimbalTask */
    TASK_ID_OLED = 4,        /* OLEDTask */
    TASK_ID_TFT = 5,         /* TFTTask */
    TASK_ID_INPUT = 6,       /* InputTask */
    TASK_ID_NETWORK = 7,     /* NetworkTask */
    TASK_ID_SCHEDULER = 8,   /* SchedulerTask */
    TASK_ID_MONITOR = 9      /* MonitorTask */
} task_id_t;

#define TASK_ID_COUNT 9      /* 合法任务 ID 范围为 1..TASK_ID_COUNT */

/* 任务主体函数类型 */
typedef void (*task_entry_t)(void *arg);

/* 任务描述（注册时填写） */
typedef struct {
    char          name[MAX_NAME];   /* 唯一名称，1..MAX_NAME-1 字符 */
    task_entry_t  entry;            /* 任务主体 */
    void         *arg;              /* 传给主体的参数 */
    int           priority;         /* 逻辑优先级 0..31，越大越高 */
    size_t        stack_bytes;      /* 线程栈字节，>=1024 且 256 对齐 */
    uint32_t      period_ms;        /* 周期；0 表示一次性任务 */
    uint32_t      deadline_ms;      /* 相对截止；period>0 时取 1..period，period=0 时须为 0 */
    criticality_t criticality;      /* 关键度（ADS 过载保护用） */
} task_desc_t;

/* 任务运行状态查询结果 */
typedef struct {
    uint16_t     task_id;           /* 管理器分配的 ID（>=1） */
    char         name[MAX_NAME];
    task_state_t state;
    int          priority;
    size_t       stack_bytes;
    uint32_t     period_ms;
    uint32_t     deadline_ms;
    uint32_t     start_time_ms;     /* 首次启动的单调时刻 */
    uint32_t     run_count;         /* 主体已执行次数 */
    uint32_t     last_exec_ms;      /* 最近一次执行时长 */
    uint32_t     avg_exec_ms;       /* 平均执行时长 */
    int          last_error;        /* 最近错误码（0 表示无） */
} task_status_t;

/* 执行日志事件（调度/统计阶段使用） */
typedef enum {
    LOG_EVT_RELEASE = 0,
    LOG_EVT_START,
    LOG_EVT_PREEMPT,
    LOG_EVT_COMPLETE,
    LOG_EVT_MISS,
    LOG_EVT_OVERRUN
} log_event_t;

typedef struct {
    uint32_t     time_ms;
    uint16_t     task_id;
    log_event_t  event;
    uint32_t     exec_ms;
    uint32_t     deadline_ms;
    int32_t      budget_left;
} exec_log_t;

#endif /* TASK_H */

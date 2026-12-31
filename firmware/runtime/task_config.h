/**
 * @file    task_config.h
 * @brief   九个系统任务的统一静态配置与注册管理（M1 第二批）。
 *
 * 设计要点：
 *   - 任务 ID 统一使用 task.h 的 task_id_t（1..9），与默认依赖表、实验配置一致。
 *   - 配置数量（9）与实际创建线程的数量解耦：注册只登记元数据，不创建线程。
 *   - 任务入口当前为明确标记的占位实现，业务逻辑未实现，后续阶段接入。
 *   - 依赖约束：仅依赖 include/ 与 task_manager，不依赖平台 API 或 ads/。
 */
#ifndef TASK_CONFIG_H
#define TASK_CONFIG_H

#include "thermo_owl.h"
#include "task.h"

/* 配置总数（固定为 TASK_ID_COUNT = 9） */
int task_config_count(void);

/* 查询任务配置（静态只读表项；id 非法返回 NULL） */
const task_desc_t *task_config_get(task_id_t id);

/* 查询任务名称（非法 id 返回 NULL） */
const char *task_config_name(task_id_t id);

/*
 * 注入/重置指定任务的业务入口（须在 task_config_register_all 之前调用）。
 * entry 为 NULL 时返回 OWL_ERR_PARAM；id 非法返回 OWL_ERR_PARAM。
 */
int  task_config_set_entry(task_id_t id, task_entry_t entry, void *arg);
void task_config_reset_entries(void);

/*
 * 统一注册九个系统任务（只注册，不创建线程）。
 * 成功返回实际注册数量（9）；失败返回负错误码，并回滚本次已注册的任务（不留下半注册状态）。
 */
int task_config_register_all(void);

/*
 * 注销九个系统任务（仅注销由本模块注册且仍存在的任务）。
 * 返回成功注销数量（>=0）。
 */
int task_config_unregister_all(void);

/*
 * 查询配置任务当前在任务管理器中的实际任务 ID（>=1）。
 * 未注册或任务已被外部注销返回 OWL_ERR_STATE；id 非法返回 OWL_ERR_PARAM。
 */
int task_config_manager_id(task_id_t id);

#endif /* TASK_CONFIG_H */

/**
 * @file    osal.h
 * @brief   OS 抽象层（OSAL）接口。所有平台差异只允许存在于 platform/ 之下。
 *
 * 上层（app / runtime / ads）只能通过本接口使用线程、时间、互斥量、队列与日志，
 * 不得直接包含 <windows.h>、<cmsis_os2.h> 或 pthread。
 *
 * 平台实现：
 *   - platform/windows/osal_windows.c        (Win32)
 *   - platform/openharmony/osal_openharmony.c (CMSIS-RTOS2，第二阶段移植)
 *
 * 完整语义契约见 docs/多线程框架设计.md、docs/接口规范.md。
 */
#ifndef OSAL_H
#define OSAL_H

#include "thermo_owl.h"

/* 永不超时的等待值 */
#define OSAL_WAIT_FOREVER 0xFFFFFFFFu

/* 不透明句柄 */
typedef struct osal_thread osal_thread_t;
typedef struct osal_mutex  osal_mutex_t;
typedef struct osal_queue  osal_queue_t;

/* ---------- 初始化 ---------- */
int osal_init(void);

/* ---------- 线程 ---------- */
osal_thread_t *osal_thread_create(const char *name,
                                  void (*entry)(void *), void *arg,
                                  size_t stack_bytes, int priority);
int  osal_thread_start(osal_thread_t *t);
int  osal_thread_stop (osal_thread_t *t);                 /* 强制停止并释放句柄 */
int  osal_thread_join (osal_thread_t *t, uint32_t timeout_ms); /* 等待结束后释放句柄 */

/* ---------- 时间 ---------- */
uint32_t osal_time_now_ms(void);   /* 单调递增毫秒 */
void     osal_sleep_ms(uint32_t ms);

/* ---------- 互斥量 ---------- */
osal_mutex_t *osal_mutex_create(void);
int  osal_mutex_lock   (osal_mutex_t *m, uint32_t timeout_ms);
int  osal_mutex_unlock (osal_mutex_t *m);
void osal_mutex_destroy(osal_mutex_t *m);

/* ---------- 消息队列（定长元素）---------- */
osal_queue_t *osal_queue_create(size_t item_bytes, size_t depth);
int  osal_queue_send   (osal_queue_t *q, const void *item, uint32_t timeout_ms);
int  osal_queue_recv   (osal_queue_t *q, void *item, uint32_t timeout_ms);
void osal_queue_destroy(osal_queue_t *q);

/* ---------- 日志 ---------- */
void osal_log(int level, const char *tag, const char *fmt, ...);

#endif /* OSAL_H */

/**
 * @file    osal_windows.c
 * @brief   OSAL 的 Windows 实现（Win32）。
 *
 * 平台边界示例：本文件是唯一允许包含 <windows.h> 的地方之一。
 * 业务层通过 include/osal.h 使用，不感知 Win32 细节。
 *
 * 本骨架实现了完整核心能力（线程/时间/互斥量/队列/日志），
 * 可直接支撑 M1 阶段的任务管理器与九线程框架。
 */
#include "osal.h"

#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0600  /* 启用 CONDITION_VARIABLE 等 Vista+ API */
#endif
#include <windows.h>
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

/* ---------------- 内部结构 ---------------- */

struct osal_thread {
    HANDLE handle;
    void (*entry)(void *);
    void  *arg;
    int    started;
};

struct osal_mutex {
    HANDLE handle; /* Win32 互斥量，支持超时等待 */
};

struct osal_queue {
    unsigned char     *buf;
    size_t             item_bytes;
    size_t             depth;
    size_t             head;
    size_t             count;
    CRITICAL_SECTION   cs;
    CONDITION_VARIABLE not_empty;
    CONDITION_VARIABLE not_full;
};

static LARGE_INTEGER g_freq;
static LARGE_INTEGER g_start;
static int           g_inited = 0;

/* ---------------- 初始化 / 时间 ---------------- */

int osal_init(void) {
    if (!g_inited) {
        QueryPerformanceFrequency(&g_freq);
        QueryPerformanceCounter(&g_start);
        g_inited = 1;
    }
    return OWL_OK;
}

uint32_t osal_time_now_ms(void) {
    LARGE_INTEGER now;
    long long elapsed;
    long long ms;
    if (!g_inited) {
        osal_init();
    }
    QueryPerformanceCounter(&now);
    elapsed = now.QuadPart - g_start.QuadPart;
    ms      = (elapsed * 1000LL) / g_freq.QuadPart;
    return (uint32_t)ms;
}

void osal_sleep_ms(uint32_t ms) {
    Sleep((DWORD)ms);
}

/* ---------------- 日志 ---------------- */

void osal_log(int level, const char *tag, const char *fmt, ...) {
    static const char *lv_name[4] = {"DEBUG", "INFO", "WARN", "ERROR"};
    va_list ap;

    if (level < 0) level = 0;
    if (level > 3) level = 3;

    fprintf(stdout, "[%7u][%-5s][%s] ",
            (unsigned)osal_time_now_ms(), lv_name[level], tag ? tag : "?");
    va_start(ap, fmt);
    vfprintf(stdout, fmt, ap);
    va_end(ap);
    fputc('\n', stdout);
    fflush(stdout);
}

/* ---------------- 线程 ---------------- */

static DWORD WINAPI osal_thread_trampoline(LPVOID p) {
    osal_thread_t *t = (osal_thread_t *)p;
    if (t->entry) {
        t->entry(t->arg);
    }
    return 0;
}

osal_thread_t *osal_thread_create(const char *name,
                                  void (*entry)(void *), void *arg,
                                  size_t stack_bytes, int priority) {
    osal_thread_t *t;
    (void)name;
    (void)priority; /* 逻辑优先级映射在 M1 完善 */

    t = (osal_thread_t *)calloc(1, sizeof(*t));
    if (!t) {
        return NULL;
    }
    t->entry   = entry;
    t->arg     = arg;
    t->started = 0;
    t->handle  = CreateThread(NULL,
                              stack_bytes ? (SIZE_T)stack_bytes : 0,
                              osal_thread_trampoline, t,
                              CREATE_SUSPENDED, NULL);
    if (!t->handle) {
        free(t);
        return NULL;
    }
    return t;
}

int osal_thread_start(osal_thread_t *t) {
    if (!t || !t->handle) return OWL_ERR_PARAM;
    if (t->started)       return OWL_ERR_STATE;
    if (ResumeThread(t->handle) == (DWORD)-1) return OWL_ERR_STATE;
    t->started = 1;
    return OWL_OK;
}

int osal_thread_stop(osal_thread_t *t) {
    if (!t) return OWL_ERR_PARAM;
    if (t->handle) {
        TerminateThread(t->handle, 0);
        CloseHandle(t->handle);
        t->handle = NULL;
    }
    free(t);
    return OWL_OK;
}

int osal_thread_join(osal_thread_t *t, uint32_t timeout_ms) {
    DWORD wait_ms, r;
    if (!t || !t->handle) return OWL_ERR_PARAM;
    wait_ms = (timeout_ms == OSAL_WAIT_FOREVER) ? INFINITE : (DWORD)timeout_ms;
    r = WaitForSingleObject(t->handle, wait_ms);
    if (r == WAIT_OBJECT_0) {
        CloseHandle(t->handle);
        free(t);
        return OWL_OK;
    }
    return (r == WAIT_TIMEOUT) ? OWL_ERR_TIMEOUT : OWL_ERR_STATE;
}

/* ---------------- 互斥量 ---------------- */

osal_mutex_t *osal_mutex_create(void) {
    osal_mutex_t *m = (osal_mutex_t *)calloc(1, sizeof(*m));
    if (!m) return NULL;
    m->handle = CreateMutexW(NULL, FALSE, NULL);
    if (!m->handle) {
        free(m);
        return NULL;
    }
    return m;
}

int osal_mutex_lock(osal_mutex_t *m, uint32_t timeout_ms) {
    DWORD wait_ms, r;
    if (!m || !m->handle) return OWL_ERR_PARAM;
    wait_ms = (timeout_ms == OSAL_WAIT_FOREVER) ? INFINITE : (DWORD)timeout_ms;
    r = WaitForSingleObject(m->handle, wait_ms);
    if (r == WAIT_OBJECT_0) return OWL_OK;
    return (r == WAIT_TIMEOUT) ? OWL_ERR_TIMEOUT : OWL_ERR_STATE;
}

int osal_mutex_unlock(osal_mutex_t *m) {
    if (!m || !m->handle) return OWL_ERR_PARAM;
    return ReleaseMutex(m->handle) ? OWL_OK : OWL_ERR_STATE;
}

void osal_mutex_destroy(osal_mutex_t *m) {
    if (!m) return;
    if (m->handle) CloseHandle(m->handle);
    free(m);
}

/* ---------------- 消息队列 ---------------- */

osal_queue_t *osal_queue_create(size_t item_bytes, size_t depth) {
    osal_queue_t *q;
    if (item_bytes == 0 || depth == 0) return NULL;
    q = (osal_queue_t *)calloc(1, sizeof(*q));
    if (!q) return NULL;
    q->buf = (unsigned char *)malloc(item_bytes * depth);
    if (!q->buf) {
        free(q);
        return NULL;
    }
    q->item_bytes = item_bytes;
    q->depth      = depth;
    q->head       = 0;
    q->count      = 0;
    InitializeCriticalSection(&q->cs);
    InitializeConditionVariable(&q->not_empty);
    InitializeConditionVariable(&q->not_full);
    return q;
}

int osal_queue_send(osal_queue_t *q, const void *item, uint32_t timeout_ms) {
    int   ret = OWL_OK;
    size_t tail;
    if (!q || !item) return OWL_ERR_PARAM;

    EnterCriticalSection(&q->cs);
    if (q->count == q->depth && timeout_ms == 0) {
        /* 满且不等待：丢弃最旧元素，返回 FULL 供调用方计数 */
        q->head = (q->head + 1) % q->depth;
        q->count--;
        ret = OWL_ERR_FULL;
    }
    while (q->count == q->depth) {
        DWORD wait_ms = (timeout_ms == OSAL_WAIT_FOREVER) ? INFINITE : (DWORD)timeout_ms;
        if (!SleepConditionVariableCS(&q->not_full, &q->cs, wait_ms)) {
            LeaveCriticalSection(&q->cs);
            return OWL_ERR_TIMEOUT;
        }
    }
    tail = (q->head + q->count) % q->depth;
    memcpy(q->buf + tail * q->item_bytes, item, q->item_bytes);
    q->count++;
    WakeConditionVariable(&q->not_empty);
    LeaveCriticalSection(&q->cs);
    return ret;
}

int osal_queue_recv(osal_queue_t *q, void *item, uint32_t timeout_ms) {
    if (!q || !item) return OWL_ERR_PARAM;

    EnterCriticalSection(&q->cs);
    if (q->count == 0 && timeout_ms == 0) {
        LeaveCriticalSection(&q->cs);
        return OWL_ERR_EMPTY;
    }
    while (q->count == 0) {
        DWORD wait_ms = (timeout_ms == OSAL_WAIT_FOREVER) ? INFINITE : (DWORD)timeout_ms;
        if (!SleepConditionVariableCS(&q->not_empty, &q->cs, wait_ms)) {
            LeaveCriticalSection(&q->cs);
            return OWL_ERR_TIMEOUT;
        }
    }
    memcpy(item, q->buf + q->head * q->item_bytes, q->item_bytes);
    q->head = (q->head + 1) % q->depth;
    q->count--;
    WakeConditionVariable(&q->not_full);
    LeaveCriticalSection(&q->cs);
    return OWL_OK;
}

void osal_queue_destroy(osal_queue_t *q) {
    if (!q) return;
    DeleteCriticalSection(&q->cs);
    free(q->buf);
    free(q);
}

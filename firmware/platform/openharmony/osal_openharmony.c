/**
 * @file    osal_openharmony.c
 * @brief   OSAL 的 OpenHarmony LiteOS-M（CMSIS-RTOS2）适配实现。
 *
 * 说明：
 *   - 仅使用 cmsis_os2.h 公开 API，供 Hi3861 / BearPi 板端移植使用。
 *   - 采用静态对象池，避免运行期动态内存碎片。
 *   - 尚未在 Hi3861 OpenHarmony SDK 环境编译与上板实测。
 */
#include "osal.h"
#include "cmsis_os2.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#define OSAL_OH_MAX_THREADS 16u
#define OSAL_OH_MAX_MUTEXES 16u
#define OSAL_OH_MAX_QUEUES  16u

struct osal_thread {
    uint8_t in_use;
    uint8_t started;
    osThreadId_t id;
    osThreadAttr_t attr;
    void (*entry)(void *);
    void *arg;
};

struct osal_mutex {
    uint8_t in_use;
    osMutexId_t id;
};

struct osal_queue {
    uint8_t in_use;
    osMessageQueueId_t id;
    size_t item_bytes;
};

static struct osal_thread g_threads[OSAL_OH_MAX_THREADS];
static struct osal_mutex  g_mutexes[OSAL_OH_MAX_MUTEXES];
static struct osal_queue  g_queues[OSAL_OH_MAX_QUEUES];

static uint32_t ms_to_ticks(uint32_t ms)
{
    if (ms == OSAL_WAIT_FOREVER) {
        return osWaitForever;
    }
    uint32_t hz = osKernelGetTickFreq();
    if (hz == 0u) {
        return ms;
    }
    return (uint32_t)(((uint64_t)ms * (uint64_t)hz + 999u) / 1000u);
}

static osPriority_t map_priority(int prio)
{
    if (prio >= 30) return osPriorityRealtime;
    if (prio >= 24) return osPriorityHigh;
    if (prio >= 18) return osPriorityAboveNormal;
    if (prio >= 12) return osPriorityNormal;
    if (prio >= 6)  return osPriorityBelowNormal;
    return osPriorityLow;
}

int osal_init(void)
{
    memset(g_threads, 0, sizeof(g_threads));
    memset(g_mutexes, 0, sizeof(g_mutexes));
    memset(g_queues, 0, sizeof(g_queues));
    return OWL_OK;
}

static void thread_trampoline(void *arg)
{
    struct osal_thread *t = (struct osal_thread *)arg;
    if (t != NULL && t->entry != NULL) {
        t->entry(t->arg);
    }
    osThreadExit();
}

osal_thread_t *osal_thread_create(const char *name,
                                  void (*entry)(void *), void *arg,
                                  size_t stack_bytes, int priority)
{
    uint32_t i;
    if (entry == NULL || stack_bytes == 0u) {
        return NULL;
    }
    for (i = 0u; i < OSAL_OH_MAX_THREADS; ++i) {
        if (g_threads[i].in_use == 0u) {
            memset(&g_threads[i], 0, sizeof(g_threads[i]));
            g_threads[i].in_use = 1u;
            g_threads[i].entry = entry;
            g_threads[i].arg = arg;
            g_threads[i].attr.name = name;
            g_threads[i].attr.stack_size = (uint32_t)stack_bytes;
            g_threads[i].attr.priority = map_priority(priority);
            return &g_threads[i];
        }
    }
    return NULL;
}

int osal_thread_start(osal_thread_t *t)
{
    if (t == NULL || t->in_use == 0u) return OWL_ERR_PARAM;
    if (t->started != 0u) return OWL_ERR_STATE;
    t->id = osThreadNew(thread_trampoline, t, &t->attr);
    if (t->id == NULL) return OWL_ERR_IO;
    t->started = 1u;
    return OWL_OK;
}

int osal_thread_stop(osal_thread_t *t)
{
    if (t == NULL || t->in_use == 0u) return OWL_ERR_PARAM;
    if (t->started != 0u && t->id != NULL) {
        (void)osThreadTerminate(t->id);
    }
    memset(t, 0, sizeof(*t));
    return OWL_OK;
}

int osal_thread_join(osal_thread_t *t, uint32_t timeout_ms)
{
    uint32_t elapsed = 0u;
    if (t == NULL || t->in_use == 0u) return OWL_ERR_PARAM;
    if (t->started == 0u || t->id == NULL) {
        memset(t, 0, sizeof(*t));
        return OWL_OK;
    }
    while (osThreadGetState(t->id) != osThreadTerminated &&
           osThreadGetState(t->id) != osThreadInactive) {
        if (timeout_ms != OSAL_WAIT_FOREVER && elapsed >= timeout_ms) {
            return OWL_ERR_TIMEOUT;
        }
        osDelay(ms_to_ticks(1u) > 0u ? ms_to_ticks(1u) : 1u);
        elapsed += 1u;
    }
    memset(t, 0, sizeof(*t));
    return OWL_OK;
}

uint32_t osal_time_now_ms(void)
{
    uint32_t hz = osKernelGetTickFreq();
    uint32_t ticks = osKernelGetTickCount();
    if (hz == 0u) return ticks;
    return (uint32_t)(((uint64_t)ticks * 1000u) / (uint64_t)hz);
}

void osal_sleep_ms(uint32_t ms)
{
    uint32_t ticks = ms_to_ticks(ms);
    (void)osDelay(ticks > 0u ? ticks : 1u);
}

osal_mutex_t *osal_mutex_create(void)
{
    uint32_t i;
    for (i = 0u; i < OSAL_OH_MAX_MUTEXES; ++i) {
        if (g_mutexes[i].in_use == 0u) {
            osMutexId_t id = osMutexNew(NULL);
            if (id == NULL) return NULL;
            g_mutexes[i].in_use = 1u;
            g_mutexes[i].id = id;
            return &g_mutexes[i];
        }
    }
    return NULL;
}

int osal_mutex_lock(osal_mutex_t *m, uint32_t timeout_ms)
{
    osStatus_t st;
    if (m == NULL || m->in_use == 0u || m->id == NULL) return OWL_ERR_PARAM;
    st = osMutexAcquire(m->id, ms_to_ticks(timeout_ms));
    if (st == osOK) return OWL_OK;
    if (st == osErrorTimeout) return OWL_ERR_TIMEOUT;
    return OWL_ERR_IO;
}

int osal_mutex_unlock(osal_mutex_t *m)
{
    if (m == NULL || m->in_use == 0u || m->id == NULL) return OWL_ERR_PARAM;
    return (osMutexRelease(m->id) == osOK) ? OWL_OK : OWL_ERR_IO;
}

void osal_mutex_destroy(osal_mutex_t *m)
{
    if (m == NULL || m->in_use == 0u) return;
    if (m->id != NULL) (void)osMutexDelete(m->id);
    memset(m, 0, sizeof(*m));
}

osal_queue_t *osal_queue_create(size_t item_bytes, size_t depth)
{
    uint32_t i;
    if (item_bytes == 0u || depth == 0u) return NULL;
    for (i = 0u; i < OSAL_OH_MAX_QUEUES; ++i) {
        if (g_queues[i].in_use == 0u) {
            osMessageQueueId_t id =
                osMessageQueueNew((uint32_t)depth, (uint32_t)item_bytes, NULL);
            if (id == NULL) return NULL;
            g_queues[i].in_use = 1u;
            g_queues[i].id = id;
            g_queues[i].item_bytes = item_bytes;
            return &g_queues[i];
        }
    }
    return NULL;
}

int osal_queue_send(osal_queue_t *q, const void *item, uint32_t timeout_ms)
{
    osStatus_t st;
    if (q == NULL || q->in_use == 0u || q->id == NULL || item == NULL) {
        return OWL_ERR_PARAM;
    }
    st = osMessageQueuePut(q->id, item, 0u, ms_to_ticks(timeout_ms));
    if (st == osOK) return OWL_OK;
    if (st == osErrorTimeout) return OWL_ERR_TIMEOUT;
    if (st == osErrorResource) return OWL_ERR_FULL;
    return OWL_ERR_IO;
}

int osal_queue_recv(osal_queue_t *q, void *item, uint32_t timeout_ms)
{
    osStatus_t st;
    if (q == NULL || q->in_use == 0u || q->id == NULL || item == NULL) {
        return OWL_ERR_PARAM;
    }
    st = osMessageQueueGet(q->id, item, NULL, ms_to_ticks(timeout_ms));
    if (st == osOK) return OWL_OK;
    if (st == osErrorTimeout) return OWL_ERR_TIMEOUT;
    if (st == osErrorResource) return OWL_ERR_EMPTY;
    return OWL_ERR_IO;
}

void osal_queue_destroy(osal_queue_t *q)
{
    if (q == NULL || q->in_use == 0u) return;
    if (q->id != NULL) (void)osMessageQueueDelete(q->id);
    memset(q, 0, sizeof(*q));
}

void osal_log(int level, const char *tag, const char *fmt, ...)
{
    va_list ap;
    const char *lvl = (level == OWL_LOG_ERROR) ? "ERROR"
                      : (level == OWL_LOG_WARN) ? "WARN"
                      : "INFO";
    printf("[%7lu][%s][%s] ", (unsigned long)osal_time_now_ms(), lvl,
           tag != NULL ? tag : "owl");
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
    printf("\n");
}

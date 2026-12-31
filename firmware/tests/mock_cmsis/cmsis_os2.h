#ifndef MOCK_CMSIS_OS2_H
#define MOCK_CMSIS_OS2_H

#include <stdint.h>

#define osWaitForever 0xFFFFFFFFu

typedef enum {
    osOK              =  0,
    osError           = -1,
    osErrorTimeout    = -2,
    osErrorResource   = -3,
    osErrorParameter  = -4
} osStatus_t;

typedef enum {
    osPriorityLow         = 8,
    osPriorityBelowNormal = 16,
    osPriorityNormal      = 24,
    osPriorityAboveNormal = 32,
    osPriorityHigh        = 40,
    osPriorityRealtime    = 48
} osPriority_t;

typedef void *osThreadId_t;
typedef void *osMutexId_t;
typedef void *osSemaphoreId_t;
typedef void *osMessageQueueId_t;

typedef void (*osThreadFunc_t)(void *argument);

typedef struct {
    const char  *name;
    uint32_t     attr_bits;
    void        *cb_mem;
    uint32_t     cb_size;
    void        *stack_mem;
    uint32_t     stack_size;
    osPriority_t priority;
} osThreadAttr_t;

osThreadId_t osThreadNew(osThreadFunc_t func, void *argument, const osThreadAttr_t *attr);
osStatus_t   osThreadTerminate(osThreadId_t thread_id);
osStatus_t   osThreadYield(void);
void         osThreadExit(void);

osSemaphoreId_t osSemaphoreNew(uint32_t max_count, uint32_t initial_count, const void *attr);
osStatus_t      osSemaphoreAcquire(osSemaphoreId_t semaphore_id, uint32_t timeout);
osStatus_t      osSemaphoreRelease(osSemaphoreId_t semaphore_id);
osStatus_t      osSemaphoreDelete(osSemaphoreId_t semaphore_id);

uint32_t   osKernelGetTickCount(void);
uint32_t   osKernelGetTickFreq(void);
osStatus_t osDelay(uint32_t ticks);

osMutexId_t osMutexNew(const void *attr);
osStatus_t  osMutexAcquire(osMutexId_t mutex_id, uint32_t timeout);
osStatus_t  osMutexRelease(osMutexId_t mutex_id);
osStatus_t  osMutexDelete(osMutexId_t mutex_id);

osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size, const void *attr);
osStatus_t         osMessageQueuePut(osMessageQueueId_t mq_id, const void *msg_ptr, uint8_t msg_prio, uint32_t timeout);
osStatus_t         osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr, uint8_t *msg_prio, uint32_t timeout);
osStatus_t         osMessageQueueDelete(osMessageQueueId_t mq_id);

#endif

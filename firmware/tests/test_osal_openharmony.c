#include <stdio.h>
#include <stdint.h>
#include <string.h>
#include "cmsis_os2.h"
#include "osal.h"

static unsigned g_checks = 0u;
static unsigned g_fails = 0u;
#define CHECK(x) do { g_checks++; if (!(x)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); g_fails++; } } while (0)

static uint32_t g_tick_freq = 1000u;
static uint32_t g_tick_count = 0u;
static uint32_t g_last_delay = 0u;
static uint32_t g_last_acq_timeout = 0u;
static osStatus_t g_next_term_status = osOK;
static osStatus_t g_next_acq_status = osOK;
static osStatus_t g_next_put_status = osOK;
static osStatus_t g_next_get_status = osOK;
static osThreadFunc_t g_last_func = NULL;
static void *g_last_arg = NULL;
static int g_dummy_thread;
static int g_dummy_sem;
static int g_dummy_mutex;
static int g_dummy_queue;
static int g_sem_deleted = 0;

osThreadId_t osThreadNew(osThreadFunc_t func, void *argument, const osThreadAttr_t *attr) { (void)attr; g_last_func = func; g_last_arg = argument; return &g_dummy_thread; }
osStatus_t osThreadTerminate(osThreadId_t thread_id) { (void)thread_id; return g_next_term_status; }
osStatus_t osThreadYield(void) { return osOK; }
void osThreadExit(void) {}
osSemaphoreId_t osSemaphoreNew(uint32_t max_count, uint32_t initial_count, const void *attr) { (void)max_count; (void)initial_count; (void)attr; return &g_dummy_sem; }
osStatus_t osSemaphoreAcquire(osSemaphoreId_t semaphore_id, uint32_t timeout) { (void)semaphore_id; g_last_acq_timeout = timeout; return g_next_acq_status; }
osStatus_t osSemaphoreRelease(osSemaphoreId_t semaphore_id) { (void)semaphore_id; return osOK; }
osStatus_t osSemaphoreDelete(osSemaphoreId_t semaphore_id) { (void)semaphore_id; g_sem_deleted++; return osOK; }
uint32_t osKernelGetTickCount(void) { return g_tick_count; }
uint32_t osKernelGetTickFreq(void) { return g_tick_freq; }
osStatus_t osDelay(uint32_t ticks) { g_last_delay = ticks; return osOK; }
osMutexId_t osMutexNew(const void *attr) { (void)attr; return &g_dummy_mutex; }
osStatus_t osMutexAcquire(osMutexId_t mutex_id, uint32_t timeout) { (void)mutex_id; g_last_acq_timeout = timeout; return g_next_acq_status; }
osStatus_t osMutexRelease(osMutexId_t mutex_id) { (void)mutex_id; return osOK; }
osStatus_t osMutexDelete(osMutexId_t mutex_id) { (void)mutex_id; return osOK; }
osMessageQueueId_t osMessageQueueNew(uint32_t msg_count, uint32_t msg_size, const void *attr) { (void)msg_count; (void)msg_size; (void)attr; return &g_dummy_queue; }
osStatus_t osMessageQueuePut(osMessageQueueId_t mq_id, const void *msg_ptr, uint8_t msg_prio, uint32_t timeout) { (void)mq_id; (void)msg_ptr; (void)msg_prio; g_last_acq_timeout = timeout; return g_next_put_status; }
osStatus_t osMessageQueueGet(osMessageQueueId_t mq_id, void *msg_ptr, uint8_t *msg_prio, uint32_t timeout) { (void)mq_id; (void)msg_ptr; (void)msg_prio; g_last_acq_timeout = timeout; return g_next_get_status; }
osStatus_t osMessageQueueDelete(osMessageQueueId_t mq_id) { (void)mq_id; return osOK; }

static int g_entry_ran = 0;
static void dummy_entry(void *arg) { (void)arg; g_entry_ran++; }

int main(void)
{
    osal_thread_t *t;
    osal_mutex_t *m;
    osal_queue_t *q;
    int val = 42;

    CHECK(osal_init() == OWL_OK);

    /* 1. Natural finish and join */
    t = osal_thread_create("t1", dummy_entry, NULL, 1024u, 20);
    CHECK(t != NULL && osal_thread_start(t) == OWL_OK);
    CHECK(osal_thread_start(t) == OWL_ERR_STATE);
    g_last_func(g_last_arg);
    CHECK(g_entry_ran == 1);
    CHECK(osal_thread_join(t, OSAL_WAIT_FOREVER) == OWL_OK);
    CHECK(g_sem_deleted == 1);

    /* 2. Join timeout keeps slot occupied */
    t = osal_thread_create("t2", dummy_entry, NULL, 1024u, 20);
    CHECK(t != NULL && osal_thread_start(t) == OWL_OK);
    g_next_acq_status = osErrorTimeout;
    CHECK(osal_thread_join(t, 10u) == OWL_ERR_TIMEOUT);
    CHECK(g_last_acq_timeout == 10u);
    g_next_acq_status = osError;
    CHECK(osal_thread_join(t, OSAL_WAIT_FOREVER) == OWL_ERR_STATE);

    /* 3. Stop failure keeps slot; stop success releases slot */
    g_next_term_status = osError;
    CHECK(osal_thread_stop(t) == OWL_ERR_STATE);
    g_next_term_status = osOK;
    CHECK(osal_thread_stop(t) == OWL_OK);

    /* 4. Tick frequency scaling: 100 Hz and 10000 Hz */
    g_tick_freq = 100u;
    osal_sleep_ms(15u);
    CHECK(g_last_delay == 2u);
    osal_sleep_ms(0u);
    g_tick_freq = 10000u;
    osal_sleep_ms(5u);
    CHECK(g_last_delay == 50u);

    /* 5. Mutex & queue timeout/full/empty */
    m = osal_mutex_create();
    CHECK(m != NULL);
    g_next_acq_status = osOK;
    CHECK(osal_mutex_lock(m, 0u) == OWL_OK && g_last_acq_timeout == 0u);
    CHECK(osal_mutex_unlock(m) == OWL_OK);
    osal_mutex_destroy(m);

    q = osal_queue_create(sizeof(int), 4u);
    CHECK(q != NULL);
    g_next_put_status = osErrorResource;
    CHECK(osal_queue_send(q, &val, 0u) == OWL_ERR_FULL);
    g_next_get_status = osErrorResource;
    CHECK(osal_queue_recv(q, &val, 0u) == OWL_ERR_EMPTY);
    osal_queue_destroy(q);

    printf("osal_openharmony mock checks=%u failures=%u\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}

/**
 * @file    test_osal.c
 * @brief   OSAL 冒烟测试：验证时间单调性、延时精度、互斥量、队列、线程。
 *
 * 返回 0 表示全部通过，非 0 表示有失败项（便于脚本判定）。
 */
#include "osal.h"
#include <stdio.h>

static int g_fail = 0;

#define CHECK(cond, msg) do {                                   \
        if (cond) { printf("  [PASS] %s\n", msg); }             \
        else      { printf("  [FAIL] %s\n", msg); g_fail++; }   \
    } while (0)

static void worker(void *arg) {
    int *flag = (int *)arg;
    osal_sleep_ms(10);
    *flag = 1;
}

int main(void) {
    osal_init();
    printf("=== test_osal ===\n");

    /* 1. 单调时钟 */
    {
        uint32_t a = osal_time_now_ms();
        osal_sleep_ms(30);
        uint32_t b = osal_time_now_ms();
        CHECK(b > a, "time strictly increases after sleep");
        CHECK((b - a) >= 20, "sleep(30) elapsed >= 20ms");
    }

    /* 2. 互斥量 */
    {
        osal_mutex_t *m = osal_mutex_create();
        int ok = (m != NULL) && (osal_mutex_lock(m, OSAL_WAIT_FOREVER) == OWL_OK)
                 && (osal_mutex_unlock(m) == OWL_OK);
        CHECK(ok, "mutex create/lock/unlock");
        osal_mutex_destroy(m);
    }

    /* 3. 队列（FIFO 顺序）*/
    {
        osal_queue_t *q = osal_queue_create(sizeof(int), 4);
        int in, out;
        int ok = 1;
        for (in = 0; in < 3; in++) {
            if (osal_queue_send(q, &in, 0) != OWL_OK) ok = 0;
        }
        for (in = 0; in < 3; in++) {
            if (osal_queue_recv(q, &out, 0) != OWL_OK || out != in) ok = 0;
        }
        CHECK(ok, "queue preserves FIFO order");
        CHECK(osal_queue_recv(q, &out, 0) == OWL_ERR_EMPTY, "queue empty returns EMPTY");
        osal_queue_destroy(q);
    }

    /* 4. 线程 */
    {
        int flag = 0;
        osal_thread_t *t = osal_thread_create("w", worker, &flag, 2048, 10);
        int ok = (t != NULL) && (osal_thread_start(t) == OWL_OK)
                 && (osal_thread_join(t, OSAL_WAIT_FOREVER) == OWL_OK);
        CHECK(ok && flag == 1, "thread runs to completion");
    }

    if (g_fail == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    }
    printf("=== %d FAILED ===\n", g_fail);
    return 1;
}

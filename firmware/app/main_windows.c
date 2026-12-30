/**
 * @file    main_windows.c
 * @brief   第一层（Windows）骨架入口。
 *
 * 当前仅用于验证「抽象接口 + 平台实现 + 构建脚本」链路可编译、可运行，
 * 并打印项目定位与 OSAL 时钟读数。九线程业务在 M1/M3 阶段接入。
 */
#include "thermo_owl.h"
#include "osal.h"
#include <stdio.h>

static void demo_thread(void *arg) {
    int *counter = (int *)arg;
    (*counter)++;
    osal_log(OWL_LOG_INFO, "demo", "worker thread ran, counter=%d", *counter);
}

int main(void) {
    uint32_t t0, t1;
    int counter = 0;
    osal_thread_t *th;

    osal_init();

    printf("==================================================\n");
    printf("  Thermo_Owl  v%s  (first-layer Windows skeleton)\n", THERMO_OWL_VERSION_STR);
    printf("  target: OpenHarmony LiteOS-M / Hi3861 (port stage 2)\n");
    printf("==================================================\n");

    osal_log(OWL_LOG_INFO, "boot", "OSAL initialized");

    /* 验证单调时钟 */
    t0 = osal_time_now_ms();
    osal_sleep_ms(100);
    t1 = osal_time_now_ms();
    osal_log(OWL_LOG_INFO, "clock", "monotonic time: %u -> %u (delta=%u ms)", t0, t1, t1 - t0);

    /* 验证线程 + 日志链路 */
    th = osal_thread_create("demo", demo_thread, &counter, 2048, 10);
    if (th) {
        osal_thread_start(th);
        osal_thread_join(th, OSAL_WAIT_FOREVER);
        osal_log(OWL_LOG_INFO, "thread", "thread joined, counter=%d", counter);
    } else {
        osal_log(OWL_LOG_ERROR, "thread", "thread_create failed");
    }

    printf("--------------------------------------------------\n");
    printf("skeleton OK. next: OSAL thread/mutex/queue -> task_manager -> scheduler\n");
    return 0;
}

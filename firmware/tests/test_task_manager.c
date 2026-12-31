/**
 * @file    test_task_manager.c
 * @brief   Runtime 任务管理器独立测试。
 *
 * 覆盖：初始化、非法参数、正常/重复注册、启动、正常运行、状态查询、
 *       停止、注销、资源释放（容量上限与复用）、多任务同时注册、一次性任务。
 *
 * 返回 0 表示全部通过。
 */
#include "task_manager.h"
#include "osal.h"

#include <stdio.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond, msg) do {                                          \
        if (cond) { printf("  [PASS] %s\n", msg); }                    \
        else      { printf("  [FAIL] %s\n", msg); g_fail++; }          \
    } while (0)

static volatile unsigned long g_hits = 0;
static void body_inc(void *arg)  { (void)arg; g_hits++; }
static volatile int g_once_ran = 0;
static void body_once(void *arg) { (void)arg; g_once_ran = 1; }

static task_desc_t make_desc(const char *name, task_entry_t e, int prio,
                             size_t stack, uint32_t period, uint32_t dl)
{
    task_desc_t d;
    size_t n;

    memset(&d, 0, sizeof(d));
    n = strlen(name);
    if (n >= MAX_NAME) n = MAX_NAME - 1;   /* 显式长度检查：最长 MAX_NAME-1 个字符 */
    memcpy(d.name, name, n);
    d.name[n] = '\0';                      /* 保证字符串以 '\0' 终止 */
    d.entry       = e;
    d.arg         = NULL;
    d.priority    = prio;
    d.stack_bytes = stack;
    d.period_ms   = period;
    d.deadline_ms = dl;
    d.criticality = CRIT_MID;
    return d;
}

/* 轮询等待任务进入期望状态（带超时上限），不以固定延时掩盖状态竞态 */
static int wait_state(const char *name, task_state_t want, uint32_t timeout_ms)
{
    uint32_t start = osal_time_now_ms();
    task_state_t st;

    for (;;) {
        if (task_get_state(name, &st) == OWL_OK && st == want) return 1;
        if ((uint32_t)(osal_time_now_ms() - start) >= timeout_ms) return 0;
        osal_sleep_ms(5);
    }
}

int main(void)
{
    task_state_t  st;
    task_status_t status;
    task_desc_t   d;
    int i, id;

    printf("=== test_task_manager ===\n");
    CHECK(task_manager_init() == OWL_OK, "init");

    /* --- 非法参数 --- */
    CHECK(task_register(NULL) == OWL_ERR_PARAM, "register NULL -> PARAM");
    d = make_desc("", body_inc, 10, 2048, 20, 20);
    CHECK(task_register(&d) == OWL_ERR_PARAM, "empty name -> PARAM");
    d = make_desc("badprio", body_inc, 99, 2048, 20, 20);
    CHECK(task_register(&d) == OWL_ERR_PARAM, "bad priority -> PARAM");
    d = make_desc("noentry", NULL, 10, 2048, 20, 20);
    CHECK(task_register(&d) == OWL_ERR_PARAM, "null entry -> PARAM");
    d = make_desc("smallstack", body_inc, 10, 128, 20, 20);
    CHECK(task_register(&d) == OWL_ERR_PARAM, "stack too small -> PARAM");
    d = make_desc("baddl", body_inc, 10, 2048, 20, 40);
    CHECK(task_register(&d) == OWL_ERR_PARAM, "deadline>period -> PARAM");

    /* --- 正常注册 --- */
    d  = make_desc("t_inc", body_inc, 10, 2048, 20, 20);
    id = task_register(&d);
    CHECK(id > 0, "register normal -> id>0");
    CHECK(task_count() == 1, "task_count == 1");

    /* --- 重复注册 --- */
    CHECK(task_register(&d) < 0, "duplicate name rejected");

    /* --- 启动 + 正常运行 --- */
    CHECK(task_start("t_inc") == OWL_OK, "task_start OK");
    osal_sleep_ms(120);
    CHECK(task_get_state("t_inc", &st) == OWL_OK && st == TASK_STATE_RUNNING,
          "state RUNNING");
    CHECK(g_hits > 0, "task body executed (hits>0)");
    CHECK(task_query_status("t_inc", &status) == OWL_OK && status.run_count > 0,
          "status run_count>0");

    /* --- 停止 --- */
    CHECK(task_stop("t_inc") == OWL_OK, "task_stop OK");
    CHECK(task_get_state("t_inc", &st) == OWL_OK && st == TASK_STATE_STOPPED,
          "state STOPPED");

    /* --- 重新启动再停止 --- */
    CHECK(task_start("t_inc") == OWL_OK, "restart OK");
    osal_sleep_ms(30);
    CHECK(task_stop("t_inc") == OWL_OK, "stop again OK");

    /* --- 注销 --- */
    CHECK(task_unregister("t_inc") == OWL_OK, "unregister OK");
    CHECK(task_count() == 0, "task_count == 0 after unregister");
    CHECK(task_get_state("t_inc", &st) == OWL_ERR_PARAM, "query unregistered -> PARAM");

    /* --- 一次性任务 --- */
    g_once_ran = 0;
    d = make_desc("once", body_once, 10, 2048, 0, 0);
    CHECK(task_register(&d) > 0, "register one-shot");
    CHECK(task_start("once") == OWL_OK, "start one-shot");
    CHECK(wait_state("once", TASK_STATE_DONE, 2000), "wait one-shot DONE");
    CHECK(g_once_ran == 1, "one-shot body ran once");
    CHECK(task_get_state("once", &st) == OWL_OK && st == TASK_STATE_DONE,
          "one-shot state DONE");

    /* DONE 是自然完成终态：task_stop 不覆盖它，只回收残留线程句柄 */
    CHECK(task_stop("once") == OWL_OK, "stop on DONE returns OK");
    CHECK(task_get_state("once", &st) == OWL_OK && st == TASK_STATE_DONE,
          "stop keeps DONE state");

    /* DONE 后可重启：回收旧句柄、重置统计并再次执行一次 */
    g_once_ran = 0;
    CHECK(task_start("once") == OWL_OK, "restart one-shot OK");
    CHECK(wait_state("once", TASK_STATE_DONE, 2000), "restart one-shot DONE");
    CHECK(g_once_ran == 1, "restart one-shot body ran once");
    CHECK(task_query_status("once", &status) == OWL_OK && status.run_count == 1,
          "restart one-shot run_count reset to 1");
    CHECK(task_unregister("once") == OWL_OK, "unregister one-shot");

    /* --- 多任务注册 + 容量上限 + 资源释放 --- */
    {
        char nm[MAX_NAME];
        int registered = 0;
        for (i = 0; i < MAX_TASKS; i++) {
            snprintf(nm, MAX_NAME, "m%d", i);
            d = make_desc(nm, body_inc, 5, 2048, 100, 100);
            if (task_register(&d) > 0) registered++;
        }
        CHECK(registered == MAX_TASKS, "register up to MAX_TASKS");
        CHECK(task_count() == MAX_TASKS, "count == MAX_TASKS");
        d = make_desc("overflow", body_inc, 5, 2048, 100, 100);
        CHECK(task_register(&d) == OWL_ERR_FULL, "register beyond limit -> FULL");

        for (i = 0; i < MAX_TASKS; i++) {
            snprintf(nm, MAX_NAME, "m%d", i);
            (void)task_unregister(nm);
        }
        CHECK(task_count() == 0, "all unregistered, count==0");

        d = make_desc("again", body_inc, 5, 2048, 100, 100);
        CHECK(task_register(&d) > 0, "register after release OK");
        (void)task_unregister("again");
    }

    CHECK(task_manager_deinit() == OWL_OK, "deinit");

    if (g_fail == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    }
    printf("=== %d FAILED ===\n", g_fail);
    return 1;
}

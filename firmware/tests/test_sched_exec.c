/**
 * @file    test_sched_exec.c
 * @brief   M2 第二批真实执行层集成测试（EDF/ADS 实际运行、事件、OVERRUN、停止回收）。
 *
 * 覆盖：
 *   E01 实例池与 init 参数校验（策略非法、任务数非法、入口缺失、核心参数非法）
 *   E02 EDF 实际运行：RELEASE/START/COMPLETE 事件序列、反馈窗口、统计（无 PREEMPT）
 *   E03 ADS 与 FIFO 双实例并行：可运行且实例隔离
 *   E04 整函数不可抢占与 OVERRUN：exec_ms > budget 时只记一次分片、OVERRUN 不被覆盖
 *   E05 反馈窗口、重复启停与 deinit 后重新初始化
 *   E06 非法调用顺序与 stop 超时/二次 join
 *   E07 生产路径：不提供覆盖表时使用 task_config_get() 的占位入口
 *   E08 截止期 MISS：入口耗时超过相对截止期但未耗尽预算，记为 DROPPED
 *
 * 口径：真实执行层永不产生 PREEMPT；事件 sink 仅拷贝 exec_log_t 值。
 */
#include <stdio.h>
#include <string.h>
#include "sched_exec.h"
#include "osal.h"

static int g_fail = 0;
static unsigned g_checks = 0;

#define CHECK(cond, msg) do {                                          \
        ++g_checks;                                                    \
        if (cond) { printf("  [PASS] %s\n", msg); }                    \
        else      { printf("  [FAIL] %s\n", msg); g_fail++; }          \
    } while (0)

/* ---------------- 事件捕获（sink 内只拷贝值） ---------------- */

#define EV_HEAD_MAX 32
typedef struct {
    unsigned total;
    unsigned release_n;
    unsigned start_n;
    unsigned preempt_n;
    unsigned complete_n;
    unsigned miss_n;
    unsigned overrun_n;
    unsigned head_n;
    struct {
        uint32_t time_ms;
        uint16_t task_id;
        log_event_t event;
    } head[EV_HEAD_MAX];
} ev_log_t;

static void ev_capture(void *user, const exec_log_t *ev)
{
    ev_log_t *log = (ev_log_t *)user;
    log->total++;
    switch (ev->event) {
    case LOG_EVT_RELEASE:  log->release_n++; break;
    case LOG_EVT_START:    log->start_n++; break;
    case LOG_EVT_PREEMPT:  log->preempt_n++; break;
    case LOG_EVT_COMPLETE: log->complete_n++; break;
    case LOG_EVT_MISS:     log->miss_n++; break;
    case LOG_EVT_OVERRUN:  log->overrun_n++; break;
    default: break;
    }
    if (log->head_n < EV_HEAD_MAX) {
        log->head[log->head_n].time_ms = ev->time_ms;
        log->head[log->head_n].task_id = ev->task_id;
        log->head[log->head_n].event = ev->event;
        log->head_n++;
    }
}

/* ---------------- 测试入口函数 ---------------- */

static void entry_count(void *arg)
{
    unsigned *cnt = (unsigned *)arg;
    (*cnt)++;
}

static void entry_overrun_25ms(void *arg)
{
    unsigned *cnt = (unsigned *)arg;
    (*cnt)++;
    osal_sleep_ms(25u);
}

static void entry_long_300ms(void *arg)
{
    unsigned *cnt = (unsigned *)arg;
    (*cnt)++;
    osal_sleep_ms(300u);
}

/* ---------------- 测试任务与参数 ---------------- */

static const ads_task_param_t k_tasks_two[] = {
    /* Wide periods/budgets keep this wall-clock integration test stable under
       host scheduling jitter while retaining repeated EDF releases. */
    {TASK_ID_SENSOR, 40u, 40u, 30u, 24, CRIT_HIGH},
    {TASK_ID_ALGORITHM, 100u, 100u, 70u, 26, CRIT_HIGH}
};

static const ads_task_param_t k_task_sensor_100[] = {
    {TASK_ID_SENSOR, 100u, 100u, 20u, 24, CRIT_HIGH}
};

static ads_params_t make_params(uint32_t window_ms)
{
    ads_params_t p = {1u, 200u, 70u, 150u, 50u, 800u, 20u, 8u, 3u, 110u, 0u, 0u};
    p.feedback_window_ms = window_ms;
    return p;
}

/* ---------------- E01 实例池与 init 参数校验 ---------------- */

static void test_pool(void)
{
    sched_exec_t *pool[SCHED_EXEC_MAX_INSTANCES];
    sched_exec_t *extra;
    unsigned i;

    sched_exec_destroy(NULL);
    for (i = 0; i < SCHED_EXEC_MAX_INSTANCES; ++i) {
        pool[i] = sched_exec_create();
        CHECK(pool[i] != NULL, "create instance from static pool");
    }
    extra = sched_exec_create();
    CHECK(extra == NULL, "create returns NULL when pool is full");
    for (i = 0; i < SCHED_EXEC_MAX_INSTANCES; ++i) sched_exec_destroy(pool[i]);
    sched_exec_destroy(pool[0]); /* 重复销毁安全 */
    extra = sched_exec_create();
    CHECK(extra != NULL, "pool slot reusable after destroy");
    sched_exec_destroy(extra);
}

static void test_init_validation(void)
{
    sched_exec_t *e = sched_exec_create();
    sched_exec_cfg_t cfg;
    sched_exec_entry_t entries[2];
    sched_exec_entry_t bad_entries[2];
    ads_task_param_t bad_tasks[2];
    ads_params_t p = make_params(100u);
    sched_exec_diag_t diag;
    load_stats_t stats;
    unsigned c1 = 0, c2 = 0;

    CHECK(e != NULL, "create exec instance for init validation");
    if (e == NULL) return;

    entries[0].task_id = TASK_ID_SENSOR;
    entries[0].entry = entry_count;
    entries[0].arg = &c1;
    entries[0].stack_bytes = 0;
    entries[1].task_id = TASK_ID_ALGORITHM;
    entries[1].entry = entry_count;
    entries[1].arg = &c2;
    entries[1].stack_bytes = 4096;

    memset(&cfg, 0, sizeof(cfg));
    cfg.policy = SCHED_EDF;
    cfg.tasks = k_tasks_two;
    cfg.task_count = 2;
    cfg.params = &p;
    cfg.entries = entries;
    cfg.entry_count = 2;

    CHECK(sched_exec_init(NULL, &cfg) == OWL_ERR_PARAM, "init(NULL) -> PARAM");
    CHECK(sched_exec_init(e, NULL) == OWL_ERR_PARAM, "init(cfg=NULL) -> PARAM");
    {
        sched_exec_cfg_t bad = cfg;
        bad.tasks = NULL;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(tasks=NULL) -> PARAM");
        bad = cfg;
        bad.task_count = 0;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(n=0) -> PARAM");
        bad = cfg;
        bad.task_count = (int)SCHED_MAX_TASKS + 1;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(n=17) -> PARAM");
        bad = cfg;
        bad.policy = (sched_policy_t)99;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(policy=99) -> PARAM");
        bad = cfg;
        bad.entry_count = -1;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(entry_count=-1) -> PARAM");
        bad = cfg;
        bad.entries = NULL;
        bad.entry_count = 1;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(entries=NULL,n=1) -> PARAM");
    }
    {
        sched_exec_cfg_t bad = cfg;
        memcpy(bad_entries, entries, sizeof(bad_entries));
        bad_entries[1].entry = NULL;
        bad.entries = bad_entries;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(entry NULL) -> PARAM");
        memcpy(bad_entries, entries, sizeof(bad_entries));
        bad_entries[1].task_id = TASK_ID_MONITOR; /* 不在任务集 */
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM,
              "init(override not in task set) -> PARAM");
        memcpy(bad_tasks, k_tasks_two, sizeof(bad_tasks));
        bad_tasks[0].period_ms = 0u;
        bad.entries = entries;
        bad.tasks = bad_tasks;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(core invalid task) -> PARAM");
        bad_tasks[0] = k_tasks_two[0];
        bad_tasks[1].task_id = 0u;
        CHECK(sched_exec_init(e, &bad) == OWL_ERR_PARAM, "init(task_id=0) -> PARAM");
    }
    CHECK(sched_exec_is_running(e) == 0, "failed init does not start or create thread");
    CHECK(sched_exec_start(e) == OWL_ERR_STATE, "start before successful init -> STATE");
    CHECK(sched_exec_stop(e, 100u) == OWL_ERR_STATE, "stop before init -> STATE");
    CHECK(sched_exec_get_diag(e, &diag) == OWL_ERR_STATE, "diag before init -> STATE");
    CHECK(sched_exec_get_diag(e, NULL) == OWL_ERR_PARAM, "diag(NULL out) -> PARAM");

    CHECK(sched_exec_init(e, &cfg) == OWL_OK, "valid init -> OK");
    CHECK(sched_exec_init(e, &cfg) == OWL_ERR_STATE, "double init -> STATE");
    CHECK(sched_exec_is_running(e) == 0, "initialized but not started");
    CHECK(sched_exec_stop(e, 100u) == OWL_ERR_STATE, "stop before start -> STATE");
    CHECK(sched_exec_collect_stats(e, 0u, &stats) == OWL_OK,
          "collect_stats allowed when initialized and not running");
    CHECK(sched_exec_get_diag(e, &diag) == OWL_OK, "diag allowed when not running");
    CHECK(diag.feedback_windows == 0u && diag.release_calls == 0u &&
          diag.entry_runs == 0u && diag.slice_records == 0u, "diag cleared before start");
    CHECK(sched_exec_deinit(e) == OWL_OK, "deinit after init (not started) -> OK");
    CHECK(sched_exec_deinit(e) == OWL_ERR_STATE, "double deinit -> STATE");
    sched_exec_destroy(e);
}

/* ---------------- E02 EDF 实际运行 ---------------- */

static void test_edf_run(void)
{
    sched_exec_t *e;
    sched_exec_cfg_t cfg;
    sched_exec_entry_t entries[2];
    ads_params_t p = make_params(100u);
    ev_log_t log;
    sched_exec_diag_t diag;
    load_stats_t stats;
    unsigned c1 = 0, c2 = 0;
    unsigned i;

    e = sched_exec_create();
    CHECK(e != NULL, "E02 create instance");
    if (e == NULL) return;

    memset(&log, 0, sizeof(log));
    entries[0].task_id = TASK_ID_SENSOR;
    entries[0].entry = entry_count;
    entries[0].arg = &c1;
    entries[0].stack_bytes = 0;
    entries[1].task_id = TASK_ID_ALGORITHM;
    entries[1].entry = entry_count;
    entries[1].arg = &c2;
    entries[1].stack_bytes = 0;

    memset(&cfg, 0, sizeof(cfg));
    cfg.policy = SCHED_EDF;
    cfg.tasks = k_tasks_two;
    cfg.task_count = 2;
    cfg.params = &p;
    cfg.start_ms = 0u;
    cfg.entries = entries;
    cfg.entry_count = 2;
    cfg.sink = ev_capture;
    cfg.sink_user = &log;

    CHECK(sched_exec_init(e, &cfg) == OWL_OK, "E02 init EDF -> OK");
    CHECK(sched_exec_start(e) == OWL_OK, "E02 start EDF -> OK");
    CHECK(sched_exec_is_running(e) == 1, "E02 running after start");
    CHECK(sched_exec_start(e) == OWL_ERR_STATE, "E02 double start -> STATE");
    CHECK(sched_exec_collect_stats(e, 0u, &stats) == OWL_ERR_STATE,
          "E02 collect_stats while running -> STATE");
    CHECK(sched_exec_get_diag(e, &diag) == OWL_ERR_STATE,
          "E02 get_diag while running -> STATE");

    osal_sleep_ms(260u);
    CHECK(sched_exec_stop(e, 2000u) == OWL_OK, "E02 stop -> OK (thread joined)");
    CHECK(sched_exec_is_running(e) == 0, "E02 not running after stop");
    CHECK(sched_exec_stop(e, 100u) == OWL_ERR_STATE, "E02 stop again -> STATE");

    CHECK(c1 >= 5u && c2 >= 2u, "E02 both task entries executed repeatedly");
    CHECK(log.release_n >= log.start_n, "E02 every START has a RELEASE");
    CHECK(log.start_n == c1 + c2, "E02 START count equals entry runs");
    CHECK(log.complete_n == log.start_n, "E02 every START completed (fast entries)");
    CHECK(log.overrun_n == 0u && log.miss_n == 0u, "E02 no overrun/miss in light load");
    CHECK(log.preempt_n == 0u, "E02 real execution layer never emits PREEMPT");
    CHECK(log.head_n >= 4u, "E02 event head captured");
    if (log.head_n >= 4u) {
        CHECK(log.head[0].event == LOG_EVT_RELEASE &&
              log.head[0].task_id == TASK_ID_SENSOR, "E02 first event RELEASE sensor");
        CHECK(log.head[1].event == LOG_EVT_RELEASE &&
              log.head[1].task_id == TASK_ID_ALGORITHM, "E02 second RELEASE algorithm");
        CHECK(log.head[2].event == LOG_EVT_START &&
              log.head[2].task_id == TASK_ID_SENSOR, "E02 EDF picks earliest deadline sensor");
        CHECK(log.head[3].event == LOG_EVT_COMPLETE &&
              log.head[3].task_id == TASK_ID_SENSOR, "E02 sensor completes");
        /*
         * RELEASE 事件时间戳为计划释放时刻（next_release），可能早于上一实际
         * 完成事件；START/COMPLETE 使用墙钟时刻，应单调非递减。
         */
        {
            uint32_t last_exec_time = 0u;
            int first = 1;
            for (i = 0u; i < log.head_n; ++i) {
                if (log.head[i].event != LOG_EVT_START &&
                    log.head[i].event != LOG_EVT_COMPLETE)
                    continue;
                if (!first &&
                    (int32_t)(log.head[i].time_ms - last_exec_time) < 0)
                    break;
                last_exec_time = log.head[i].time_ms;
                first = 0;
            }
            CHECK(i == log.head_n, "E02 START/COMPLETE event times are monotonic");
        }
    }

    CHECK(sched_exec_get_diag(e, &diag) == OWL_OK, "E02 diag after stop -> OK");
    CHECK(diag.release_calls == log.release_n, "E02 diag release_calls matches events");
    CHECK(diag.entry_runs == c1 + c2, "E02 diag entry_runs matches entries");
    CHECK(diag.slice_records == diag.entry_runs, "E02 one slice record per entry run");
    CHECK(diag.feedback_windows >= 2u, "E02 feedback windows processed (260ms/100ms)");

    CHECK(sched_exec_collect_stats(e, osal_time_now_ms(), &stats) == OWL_OK,
          "E02 collect_stats after stop -> OK");
    CHECK(stats.context_switches == log.start_n, "E02 context_switches equals START count");
    CHECK(stats.overrun_jobs == 0u && stats.dropped_jobs == 0u,
          "E02 no overrun or dropped jobs");
    CHECK(sched_exec_deinit(e) == OWL_OK, "E02 deinit -> OK");
    sched_exec_destroy(e);
}

/* ---------------- E03 ADS 与 FIFO 双实例并行 ---------------- */

static void test_ads_and_isolation(void)
{
    static const ads_task_param_t tasks_b[] = {
        {TASK_ID_MONITOR, 30u, 30u, 5u, 8, CRIT_LOW}
    };
    sched_exec_t *ea, *eb;
    sched_exec_cfg_t ca, cb;
    sched_exec_entry_t ea_entries[2], eb_entries[1];
    ads_params_t p = make_params(100u);
    ev_log_t la, lb;
    sched_exec_diag_t da, db;
    unsigned a1 = 0, a2 = 0, b1 = 0;

    ea = sched_exec_create();
    eb = sched_exec_create();
    CHECK(ea != NULL && eb != NULL, "E03 create two exec instances");
    if (ea == NULL || eb == NULL) {
        sched_exec_destroy(ea);
        sched_exec_destroy(eb);
        return;
    }

    memset(&la, 0, sizeof(la));
    memset(&lb, 0, sizeof(lb));
    ea_entries[0] = (sched_exec_entry_t){TASK_ID_SENSOR, entry_count, &a1, 0};
    ea_entries[1] = (sched_exec_entry_t){TASK_ID_ALGORITHM, entry_count, &a2, 0};
    eb_entries[0] = (sched_exec_entry_t){TASK_ID_MONITOR, entry_count, &b1, 0};

    memset(&ca, 0, sizeof(ca));
    ca.policy = SCHED_ADS;
    ca.tasks = k_tasks_two;
    ca.task_count = 2;
    ca.params = &p;
    ca.entries = ea_entries;
    ca.entry_count = 2;
    ca.sink = ev_capture;
    ca.sink_user = &la;

    memset(&cb, 0, sizeof(cb));
    cb.policy = SCHED_FIFO;
    cb.tasks = tasks_b;
    cb.task_count = 1;
    cb.params = &p;
    cb.entries = eb_entries;
    cb.entry_count = 1;
    cb.sink = ev_capture;
    cb.sink_user = &lb;

    CHECK(sched_exec_init(ea, &ca) == OWL_OK, "E03 init ADS instance -> OK");
    CHECK(sched_exec_init(eb, &cb) == OWL_OK, "E03 init FIFO instance -> OK");
    CHECK(sched_exec_start(ea) == OWL_OK, "E03 start ADS instance -> OK");
    CHECK(sched_exec_start(eb) == OWL_OK, "E03 start FIFO instance -> OK");

    osal_sleep_ms(180u);
    CHECK(sched_exec_stop(ea, 2000u) == OWL_OK, "E03 stop ADS instance -> OK");
    CHECK(sched_exec_stop(eb, 2000u) == OWL_OK, "E03 stop FIFO instance -> OK");

    CHECK(a1 >= 2u && a2 >= 1u, "E03 ADS instance executed its own entries");
    CHECK(b1 >= 2u, "E03 FIFO instance executed its own entry");
    CHECK(la.start_n == a1 + a2, "E03 ADS START count matches own counters");
    CHECK(lb.start_n == b1, "E03 FIFO START count matches own counter");
    CHECK(la.release_n >= la.start_n && lb.release_n >= lb.start_n,
          "E03 both instances emitted RELEASE before START");
    CHECK(la.preempt_n == 0u && lb.preempt_n == 0u,
          "E03 both real instances emit no PREEMPT");
    CHECK(sched_exec_get_diag(ea, &da) == OWL_OK &&
          sched_exec_get_diag(eb, &db) == OWL_OK, "E03 diag both instances");
    CHECK(da.entry_runs == a1 + a2 && db.entry_runs == b1,
          "E03 diag counters are per instance");
    CHECK(da.feedback_windows >= 1u && db.feedback_windows >= 1u,
          "E03 both instances processed feedback windows");

    CHECK(sched_exec_deinit(ea) == OWL_OK && sched_exec_deinit(eb) == OWL_OK,
          "E03 deinit both instances -> OK");
    sched_exec_destroy(ea);
    sched_exec_destroy(eb);
}

/* ---------------- E04 OVERRUN（整函数不可抢占） ---------------- */

static const ads_task_param_t k_tasks_overrun[] = {
    {TASK_ID_SENSOR, 200u, 200u, 2u, 24, CRIT_HIGH}
};

static void test_overrun(void)
{
    sched_exec_t *e;
    sched_exec_cfg_t cfg;
    sched_exec_entry_t entries[1];
    ads_params_t p = make_params(1000u);
    ev_log_t log;
    sched_exec_diag_t diag;
    load_stats_t stats;
    unsigned cnt = 0;
    unsigned i;

    e = sched_exec_create();
    CHECK(e != NULL, "E04 create instance");
    if (e == NULL) return;

    memset(&log, 0, sizeof(log));
    entries[0].task_id = TASK_ID_SENSOR;
    entries[0].entry = entry_overrun_25ms;
    entries[0].arg = &cnt;
    entries[0].stack_bytes = 0;

    memset(&cfg, 0, sizeof(cfg));
    cfg.policy = SCHED_EDF;
    cfg.tasks = k_tasks_overrun;
    cfg.task_count = 1;
    cfg.params = &p;
    cfg.entries = entries;
    cfg.entry_count = 1;
    cfg.sink = ev_capture;
    cfg.sink_user = &log;

    CHECK(sched_exec_init(e, &cfg) == OWL_OK, "E04 init -> OK");
    CHECK(sched_exec_start(e) == OWL_OK, "E04 start -> OK");
    for (i = 0; i < 1000u && cnt == 0u; ++i) osal_sleep_ms(1u);
    CHECK(cnt == 1u, "E04 entry started");
    osal_sleep_ms(60u); /* 让 25ms 的整函数返回并完成记账 */
    CHECK(sched_exec_stop(e, 2000u) == OWL_OK, "E04 stop -> OK");

    CHECK(cnt == 1u, "E04 entry ran once (whole function, no mid-function preemption)");
    CHECK(log.release_n == 1u && log.start_n == 1u, "E04 one release and one start");
    CHECK(log.overrun_n == 1u, "E04 slice >= budget marks OVERRUN after entry returns");
    CHECK(log.complete_n == 0u, "E04 on_job_complete does not overwrite OVERRUN");
    CHECK(log.miss_n == 0u && log.preempt_n == 0u,
          "E04 no MISS event and no PREEMPT in real layer");
    CHECK(sched_exec_get_diag(e, &diag) == OWL_OK, "E04 diag -> OK");
    CHECK(diag.slice_records == 1u && diag.entry_runs == 1u,
          "E04 exactly one slice record for exec_ms > quantum_ms");
    CHECK(diag.feedback_windows == 0u, "E04 no feedback window within test window/time");
    CHECK(sched_exec_collect_stats(e, osal_time_now_ms(), &stats) == OWL_OK,
          "E04 collect_stats -> OK");
    CHECK(stats.total_jobs == 1u && stats.miss_jobs == 1u &&
          stats.overrun_jobs == 1u, "E04 OVERRUN counts miss+overrun");
    CHECK(stats.dropped_jobs == 0u && stats.completed_jobs == 0u,
          "E04 OVERRUN counts no dropped and no completed");
    CHECK(stats.context_switches == 1u, "E04 one START => one context switch");
    CHECK(sched_exec_deinit(e) == OWL_OK, "E04 deinit -> OK");
    sched_exec_destroy(e);
}

/* ---------------- E05 反馈窗口与重新初始化 ---------------- */

static const ads_task_param_t k_task_fast[] = {
    {TASK_ID_SENSOR, 20u, 20u, 5u, 24, CRIT_HIGH}
};

static void test_feedback_and_restart(void)
{
    sched_exec_t *e;
    sched_exec_cfg_t cfg;
    sched_exec_entry_t entries[1];
    ads_params_t p = make_params(100u);
    sched_exec_diag_t d1, d2;
    unsigned cnt = 0;
    unsigned after_first;

    e = sched_exec_create();
    CHECK(e != NULL, "E05 create instance");
    if (e == NULL) return;

    entries[0] = (sched_exec_entry_t){TASK_ID_SENSOR, entry_count, &cnt, 0};
    memset(&cfg, 0, sizeof(cfg));
    cfg.policy = SCHED_EDF;
    cfg.tasks = k_task_fast;
    cfg.task_count = 1;
    cfg.params = &p;
    cfg.entries = entries;
    cfg.entry_count = 1;

    CHECK(sched_exec_init(e, &cfg) == OWL_OK, "E05 init round 1 -> OK");
    CHECK(sched_exec_start(e) == OWL_OK, "E05 start round 1 -> OK");
    osal_sleep_ms(360u);
    CHECK(sched_exec_stop(e, 2000u) == OWL_OK, "E05 stop round 1 -> OK");
    CHECK(sched_exec_get_diag(e, &d1) == OWL_OK, "E05 diag round 1 -> OK");
    CHECK(d1.feedback_windows >= 3u, "E05 round 1 processed >= 3 feedback windows");
    CHECK(d1.entry_runs >= 8u, "E05 round 1 executed fast task repeatedly");
    CHECK(d1.entry_runs == cnt, "E05 round 1 diag matches entry counter");

    after_first = cnt;
    osal_sleep_ms(40u);
    CHECK(cnt == after_first, "E05 thread exited after stop (entry count frozen)");

    CHECK(sched_exec_deinit(e) == OWL_OK, "E05 deinit round 1 -> OK");
    CHECK(sched_exec_init(e, &cfg) == OWL_OK, "E05 re-init after deinit -> OK");
    CHECK(sched_exec_start(e) == OWL_OK, "E05 start round 2 -> OK");
    osal_sleep_ms(130u);
    CHECK(sched_exec_stop(e, 2000u) == OWL_OK, "E05 stop round 2 -> OK");
    CHECK(sched_exec_get_diag(e, &d2) == OWL_OK, "E05 diag round 2 -> OK");
    CHECK(d2.feedback_windows >= 1u, "E05 round 2 processed feedback window");
    CHECK(d2.entry_runs == cnt - after_first, "E05 round 2 diag reset and matches delta");
    CHECK(d2.release_calls >= d2.entry_runs, "E05 round 2 release >= entry runs");
    CHECK(sched_exec_deinit(e) == OWL_OK, "E05 deinit round 2 -> OK");
    sched_exec_destroy(e);
}

/* ---------------- E06 非法调用顺序与 stop 超时 ---------------- */

static const ads_task_param_t k_task_long[] = {
    {TASK_ID_SENSOR, 1000u, 1000u, 500u, 24, CRIT_HIGH}
};

static void test_call_order_and_stop_timeout(void)
{
    sched_exec_t *e;
    sched_exec_cfg_t cfg;
    sched_exec_entry_t entries[2];
    ads_params_t p = make_params(100u);
    sched_exec_diag_t diag;
    unsigned c1 = 0, c2 = 0;
    unsigned long_run = 0;
    unsigned i;

    e = sched_exec_create();
    CHECK(e != NULL, "E06 create instance for call order");
    if (e == NULL) return;

    entries[0] = (sched_exec_entry_t){TASK_ID_SENSOR, entry_count, &c1, 0};
    entries[1] = (sched_exec_entry_t){TASK_ID_ALGORITHM, entry_count, &c2, 0};
    memset(&cfg, 0, sizeof(cfg));
    cfg.policy = SCHED_EDF;
    cfg.tasks = k_tasks_two;
    cfg.task_count = 2;
    cfg.params = &p;
    cfg.entries = entries;
    cfg.entry_count = 2;

    CHECK(sched_exec_init(e, &cfg) == OWL_OK, "E06 init -> OK");
    CHECK(sched_exec_start(e) == OWL_OK, "E06 start -> OK");
    CHECK(sched_exec_init(e, &cfg) == OWL_ERR_STATE, "E06 re-init while running -> STATE");
    CHECK(sched_exec_deinit(e) == OWL_ERR_STATE, "E06 deinit while running -> STATE");
    CHECK(sched_exec_stop(e, 2000u) == OWL_OK, "E06 stop -> OK");
    CHECK(sched_exec_stop(e, 100u) == OWL_ERR_STATE, "E06 stop again -> STATE");
    CHECK(sched_exec_deinit(e) == OWL_OK, "E06 deinit -> OK");
    CHECK(sched_exec_deinit(e) == OWL_ERR_STATE, "E06 double deinit -> STATE");
    sched_exec_destroy(e);

    /* stop 超时：正在执行的 entry 不被打断，超时后可再次 stop 回收 */
    e = sched_exec_create();
    CHECK(e != NULL, "E06 create instance for stop timeout");
    if (e == NULL) return;
    entries[0] = (sched_exec_entry_t){TASK_ID_SENSOR, entry_long_300ms, &long_run, 0};
    memset(&cfg, 0, sizeof(cfg));
    cfg.policy = SCHED_EDF;
    cfg.tasks = k_task_long;
    cfg.task_count = 1;
    cfg.params = &p;
    cfg.entries = entries;
    cfg.entry_count = 1;

    CHECK(sched_exec_init(e, &cfg) == OWL_OK, "E06 init long entry -> OK");
    CHECK(sched_exec_start(e) == OWL_OK, "E06 start long entry -> OK");
    for (i = 0; i < 200u && long_run == 0u; ++i) osal_sleep_ms(2u);
    CHECK(long_run == 1u, "E06 long entry started");
    CHECK(sched_exec_stop(e, 20u) == OWL_ERR_TIMEOUT,
          "E06 stop(20ms) while entry runs -> TIMEOUT");
    CHECK(sched_exec_is_running(e) == 1, "E06 still running after stop timeout");
    CHECK(sched_exec_get_diag(e, &diag) == OWL_ERR_STATE,
          "E06 diag while still running -> STATE");
    CHECK(sched_exec_stop(e, 3000u) == OWL_OK, "E06 second stop joins after entry returns");
    CHECK(sched_exec_is_running(e) == 0, "E06 not running after second stop");
    CHECK(long_run == 1u, "E06 long entry not interrupted (run count stays 1)");
    CHECK(sched_exec_get_diag(e, &diag) == OWL_OK, "E06 diag -> OK");
    CHECK(diag.entry_runs == 1u, "E06 one whole-function execution recorded");
    CHECK(sched_exec_deinit(e) == OWL_OK, "E06 deinit -> OK");
    sched_exec_destroy(e);
}

/* ---------------- E07 生产路径（task_config_get 占位入口） ---------------- */

static void test_production_entry_path(void)
{
    sched_exec_t *e;
    sched_exec_cfg_t cfg;
    ads_params_t p = make_params(200u);
    ev_log_t log;
    sched_exec_diag_t diag;

    e = sched_exec_create();
    CHECK(e != NULL, "E07 create instance");
    if (e == NULL) return;

    memset(&log, 0, sizeof(log));
    memset(&cfg, 0, sizeof(cfg));
    cfg.policy = SCHED_EDF;
    cfg.tasks = k_task_sensor_100;
    cfg.task_count = 1;
    cfg.params = &p;
    cfg.entries = NULL;
    cfg.entry_count = 0;
    cfg.sink = ev_capture;
    cfg.sink_user = &log;

    CHECK(sched_exec_init(e, &cfg) == OWL_OK, "E07 init production path -> OK");
    CHECK(sched_exec_start(e) == OWL_OK, "E07 start production path -> OK");
    osal_sleep_ms(150u);
    CHECK(sched_exec_stop(e, 2000u) == OWL_OK, "E07 stop -> OK");

    CHECK(log.release_n >= 1u, "E07 production RELEASE observed");
    CHECK(log.start_n >= 1u && log.complete_n == log.start_n,
          "E07 placeholder entry ran and completed (no manual override)");
    CHECK(log.overrun_n == 0u && log.miss_n == 0u && log.preempt_n == 0u,
          "E07 healthy run emits no overrun/miss/preempt");
    CHECK(sched_exec_get_diag(e, &diag) == OWL_OK, "E07 diag -> OK");
    CHECK(diag.entry_runs == log.start_n, "E07 diag matches production entry runs");
    CHECK(sched_exec_deinit(e) == OWL_OK, "E07 deinit -> OK");
    sched_exec_destroy(e);
}

static void test_deadline_miss(void)
{
    static const ads_task_param_t task[] = {{TASK_ID_SENSOR,100u,10u,50u,24,CRIT_HIGH}};
    sched_exec_t *e=sched_exec_create(); sched_exec_cfg_t cfg; sched_exec_entry_t entry;
    ads_params_t p=make_params(200u); ev_log_t log; load_stats_t stats; unsigned count=0;
    CHECK(e!=NULL,"E08 create instance"); if(!e)return;
    memset(&cfg,0,sizeof(cfg)); memset(&log,0,sizeof(log));
    entry.task_id=TASK_ID_SENSOR;entry.entry=entry_overrun_25ms;entry.arg=&count;entry.stack_bytes=0u;
    cfg.policy=SCHED_EDF;cfg.tasks=task;cfg.task_count=1;cfg.params=&p;cfg.entries=&entry;cfg.entry_count=1;cfg.sink=ev_capture;cfg.sink_user=&log;
    CHECK(sched_exec_init(e,&cfg)==OWL_OK,"E08 init -> OK");
    CHECK(sched_exec_start(e)==OWL_OK,"E08 start -> OK");
    osal_sleep_ms(60u);
    CHECK(sched_exec_stop(e,1000u)==OWL_OK,"E08 stop joins thread");
    CHECK(count==1u,"E08 controlled entry ran once");
    CHECK(log.release_n==1u&&log.start_n==1u&&log.miss_n==1u,"E08 RELEASE/START/MISS observed");
    CHECK(log.complete_n==0u&&log.overrun_n==0u&&log.preempt_n==0u,"E08 deadline miss is DROPPED without complete/overrun/preempt");
    CHECK(sched_exec_collect_stats(e,osal_time_now_ms(),&stats)==OWL_OK,"E08 collect stats");
    CHECK(stats.miss_jobs==1u&&stats.dropped_jobs==1u&&stats.overrun_jobs==0u&&stats.completed_jobs==0u,"E08 miss/dropped statistics");
    CHECK(sched_exec_deinit(e)==OWL_OK,"E08 deinit");sched_exec_destroy(e);
}

int main(void)
{
    int rc;

    printf("=== test_sched_exec ===\n");
    rc = osal_init();
    if (rc != OWL_OK) {
        printf("[FAIL] osal_init failed: %d\n", rc);
        return 1;
    }

    printf("-- E01 pool --\n");
    test_pool();
    printf("-- E01 init validation --\n");
    test_init_validation();
    printf("-- E02 EDF run --\n");
    test_edf_run();
    printf("-- E03 ADS isolation --\n");
    test_ads_and_isolation();
    printf("-- E04 overrun --\n");
    test_overrun();
    printf("-- E05 feedback/restart --\n");
    test_feedback_and_restart();
    printf("-- E06 call order/stop timeout --\n");
    test_call_order_and_stop_timeout();
    printf("-- E07 production path --\n");
    test_production_entry_path();
    printf("-- E08 deadline MISS --\n");
    test_deadline_miss();

    printf("checks=%u failures=%d\n", g_checks, g_fail);
    if (g_fail == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    }
    printf("=== %d FAILED ===\n", g_fail);
    return 1;
}

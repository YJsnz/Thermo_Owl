/**
 * @file    test_task_runtime.c
 * @brief   M1 第二批 Runtime 独立测试：九任务配置、依赖管理、拓扑启停顺序、并发与生命周期。
 *
 * 覆盖 12 类：
 *   T01 九任务配置完整性（ID/名称/参数/栈预算）
 *   T02 统一注册与配置/线程解耦
 *   T03 依赖完整性检查与缺失依赖报错
 *   T04 循环依赖检测
 *   T05 拓扑排序正确性与确定性
 *   T06 按依赖顺序启动（事件顺序验证）
 *   T07 启动失败记录与回滚（仅回滚本次启动、逆序、不误停已有任务）
 *   T08 按依赖逆序停止（事件顺序验证）
 *   T09 多任务并发运行
 *   T10 重复启动/停止幂等与边界
 *   T11 运行中注销与停止边界
 *   T12 多轮启停稳定性与资源释放
 *
 * 说明：顺序验证使用默认关闭的测试事件钩子（task_runtime_set_event_hook），
 *       记录实际 start/stop/rollback 操作的事件与任务 ID；不注册钩子时不影响 Runtime。
 * 返回 0 表示全部通过。
 */
#include "task_config.h"
#include "task_runtime.h"
#include "task_manager.h"
#include "osal.h"

#include <stdio.h>
#include <string.h>

static int g_fail = 0;
#define CHECK(cond, msg) do {                                          \
        if (cond) { printf("  [PASS] %s\n", msg); }                    \
        else      { printf("  [FAIL] %s\n", msg); g_fail++; }          \
    } while (0)

/* ---------------- 期望配置（与 docs/多线程框架设计.md §3 一致） ---------------- */

typedef struct {
    task_id_t    id;
    const char  *name;
    int          prio;
    size_t       stack;
    uint32_t     period;
    uint32_t     deadline;
    criticality_t crit;
} cfg_expect_t;

static const cfg_expect_t k_expect[TASK_ID_COUNT] = {
    { TASK_ID_SENSOR,    "SensorTask",    24, 2048,  100,  100, CRIT_HIGH },
    { TASK_ID_ALGORITHM, "AlgorithmTask", 26, 3072,  200,  200, CRIT_HIGH },
    { TASK_ID_GIMBAL,    "GimbalTask",    22, 2048,  100,  100, CRIT_MID  },
    { TASK_ID_OLED,      "OLEDTask",      18, 2048,  200,  200, CRIT_MID  },
    { TASK_ID_TFT,       "TFTTask",       14, 2560,  500,  500, CRIT_LOW  },
    { TASK_ID_INPUT,     "InputTask",     20, 1536,  100,  100, CRIT_MID  },
    { TASK_ID_NETWORK,   "NetworkTask",   16, 3072, 1000, 1000, CRIT_MID  },
    { TASK_ID_SCHEDULER, "SchedulerTask", 30, 2048,   50,   50, CRIT_HIGH },
    { TASK_ID_MONITOR,   "MonitorTask",    8, 2048, 1000, 1000, CRIT_LOW  }
};

/* ---------------- 测试事件记录（默认关闭，仅测试注册） ---------------- */

#define EVT_MAX 256
typedef struct {
    task_runtime_event_t evt;
    task_id_t            id;
} evt_rec_t;

static evt_rec_t g_evts[EVT_MAX];
static int       g_evt_n = 0;

static void evt_reset(void)
{
    g_evt_n = 0;
}

static void evt_hook(task_runtime_event_t evt, task_id_t id, void *ctx)
{
    (void)ctx;
    if (g_evt_n < EVT_MAX) {
        g_evts[g_evt_n].evt = evt;
        g_evts[g_evt_n].id  = id;
        g_evt_n++;
    }
}

static int evt_count(task_runtime_event_t evt)
{
    int i, c = 0;
    for (i = 0; i < g_evt_n; i++) {
        if (g_evts[i].evt == evt) c++;
    }
    return c;
}

/* 第 nth(从 0 开始) 个指定类型事件的记录下标；不存在返回 -1 */
static int evt_index(task_runtime_event_t evt, task_id_t id, int nth)
{
    int i;
    for (i = 0; i < g_evt_n; i++) {
        if (g_evts[i].evt == evt && g_evts[i].id == id) {
            if (nth == 0) return i;
            nth--;
        }
    }
    return -1;
}

/* 第 n 个指定类型事件对应的任务 ID；不存在返回 -1 */
static int evt_nth_id(task_runtime_event_t evt, int n)
{
    int i, k = 0;
    for (i = 0; i < g_evt_n; i++) {
        if (g_evts[i].evt == evt) {
            if (k == n) return (int)g_evts[i].id;
            k++;
        }
    }
    return -1;
}

static int evt_before(task_runtime_event_t evt, task_id_t a, task_id_t b)
{
    int ia = evt_index(evt, a, 0);
    int ib = evt_index(evt, b, 0);
    return ia >= 0 && ib >= 0 && ia < ib;
}

/* ---------------- 故障注入钩子（默认关闭） ---------------- */

static task_id_t g_fault_task = TASK_ID_NONE;
static int       g_fault_rc   = OWL_OK;

static int fault_hook(task_id_t task, void *ctx)
{
    (void)ctx;
    return (task == g_fault_task) ? g_fault_rc : OWL_OK;
}

/* ---------------- 辅助 ---------------- */

static void begin_group(void)
{
    g_fault_task = TASK_ID_NONE;
    g_fault_rc   = OWL_OK;
    task_runtime_set_fault_hook(NULL, NULL);
    task_runtime_set_event_hook(NULL, NULL);
    task_runtime_deps_reset();
    evt_reset();
    (void)task_manager_init();
}

static void end_group(void)
{
    task_runtime_set_fault_hook(NULL, NULL);
    task_runtime_set_event_hook(NULL, NULL);
    (void)task_manager_deinit();
}

static void noop_entry(void *arg)
{
    (void)arg;
}

static task_desc_t make_desc(const char *name, task_entry_t entry,
                             int prio, size_t stack, uint32_t period, uint32_t dl)
{
    task_desc_t d;
    size_t n;

    memset(&d, 0, sizeof(d));
    n = strlen(name);
    if (n >= MAX_NAME) n = MAX_NAME - 1;
    memcpy(d.name, name, n);
    d.name[n]     = '\0';
    d.entry       = entry;
    d.arg         = NULL;
    d.priority    = prio;
    d.stack_bytes = stack;
    d.period_ms   = period;
    d.deadline_ms = dl;
    d.criticality = CRIT_MID;
    return d;
}

static int register_all_ok(void)
{
    return task_config_register_all() == TASK_ID_COUNT;
}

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

static int wait_run_count(const char *name, uint32_t min_count, uint32_t timeout_ms)
{
    uint32_t start = osal_time_now_ms();
    task_status_t status;

    for (;;) {
        if (task_query_status(name, &status) == OWL_OK && status.run_count >= min_count) return 1;
        if ((uint32_t)(osal_time_now_ms() - start) >= timeout_ms) return 0;
        osal_sleep_ms(5);
    }
}

static int order_pos(const task_id_t *order, int n, task_id_t id)
{
    int i;
    for (i = 0; i < n; i++) {
        if (order[i] == id) return i;
    }
    return -1;
}

/* ---------------- T01 配置完整性 ---------------- */

static void test_01_config(void)
{
    int i;
    size_t total = 0;

    printf("[T01] nine-task config completeness\n");
    begin_group();

    CHECK(task_config_count() == TASK_ID_COUNT, "config count == 9");
    CHECK(task_config_get(TASK_ID_NONE) == NULL, "config id 0 -> NULL");
    CHECK(task_config_get((task_id_t)10) == NULL, "config id 10 -> NULL");
    CHECK(task_config_get((task_id_t)(-1)) == NULL, "config id -1 -> NULL");
    CHECK(task_config_name(TASK_ID_NONE) == NULL, "config name id 0 -> NULL");

    for (i = 0; i < TASK_ID_COUNT; i++) {
        const cfg_expect_t *e = &k_expect[i];
        const task_desc_t *d = task_config_get(e->id);
        char msg[96];
        int ok;

        ok = (d != NULL) &&
             (task_config_name(e->id) != NULL) &&
             (strcmp(task_config_name(e->id), e->name) == 0) &&
             (strcmp(d->name, e->name) == 0) &&
             (d->entry != NULL) &&
             (d->priority == e->prio) &&
             (d->stack_bytes == e->stack) &&
             (d->period_ms == e->period) &&
             (d->deadline_ms == e->deadline) &&
             (d->criticality == e->crit);
        snprintf(msg, sizeof(msg), "config #%d %s matches design table", (int)e->id, e->name);
        CHECK(ok, msg);
        if (d) total += d->stack_bytes;
    }

    CHECK(total == 20480u, "total stack == 20480 bytes");
    CHECK(total <= 24u * 1024u, "total stack <= 24 KB budget");
    CHECK(strcmp(task_config_name(TASK_ID_INPUT), "InputTask") == 0, "ID 6 is InputTask");
    CHECK(strcmp(task_config_name(TASK_ID_NETWORK), "NetworkTask") == 0, "ID 7 is NetworkTask");
    CHECK(task_count() == 0, "config registration is decoupled from thread creation");

    end_group();
}

/* ---------------- T02 统一注册与解耦 ---------------- */

static void test_02_register(void)
{
    task_desc_t pre;
    task_state_t st;
    task_status_t status;
    int i, all_ok = 1;

    printf("[T02] unified registration and decoupling\n");
    begin_group();

    CHECK(task_config_manager_id(TASK_ID_SENSOR) == OWL_ERR_STATE,
          "manager id before register -> STATE");
    CHECK(task_config_manager_id(TASK_ID_NONE) == OWL_ERR_PARAM,
          "manager id id=0 -> PARAM");

    pre = make_desc("pre0", noop_entry, 10, 2048, 200, 200);
    CHECK(task_register(&pre) == 1, "pre-registered custom task gets manager id 1");

    CHECK(task_config_register_all() == TASK_ID_COUNT, "register_all returns 9");
    CHECK(task_count() == TASK_ID_COUNT + 1, "task_count == 10 (custom + nine)");
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        const char *nm = task_config_name((task_id_t)i);
        if (task_config_manager_id((task_id_t)i) != i + 1) all_ok = 0;
        if (task_get_state(nm, &st) != OWL_OK || st != TASK_STATE_CREATED) all_ok = 0;
        if (task_query_status(nm, &status) != OWL_OK || status.run_count != 0) all_ok = 0;
    }
    CHECK(all_ok, "manager id mapping (id+1) and all CREATED with run_count 0");

    CHECK(task_config_register_all() < 0, "duplicate register_all rejected");
    CHECK(task_count() == TASK_ID_COUNT + 1, "rejected duplicate leaves existing tasks intact");
    CHECK(task_config_manager_id(TASK_ID_MONITOR) == TASK_ID_COUNT + 1,
          "manager id mapping preserved after rejected duplicate");

    CHECK(task_config_unregister_all() == TASK_ID_COUNT, "unregister_all returns 9");
    CHECK(task_count() == 1, "only custom task remains");
    CHECK(task_config_manager_id(TASK_ID_SENSOR) == OWL_ERR_STATE,
          "manager id cleared after unregister");
    CHECK(task_unregister("pre0") == OWL_OK, "unregister custom task");
    CHECK(task_count() == 0, "task_count == 0");

    end_group();
}

/* ---------------- T03 依赖完整性 / 缺失依赖 ---------------- */

static void test_03_dependency_missing(void)
{
    task_id_t order[TASK_ID_COUNT];
    task_runtime_start_result_t res;
    task_state_t st;
    int i, all_created = 1;

    printf("[T03] dependency completeness and missing dependency\n");
    begin_group();
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default dependency table");
    CHECK(register_all_ok(), "register nine tasks");

    CHECK(task_unregister("SensorTask") == OWL_OK, "unregister SensorTask to create missing dependency");
    CHECK(task_runtime_deps_validate() == OWL_ERR_DEP, "validate -> ERR_DEP");
    CHECK(task_runtime_dep_check(TASK_ID_ALGORITHM) == OWL_ERR_DEP, "dep_check(Algorithm) -> ERR_DEP");
    CHECK(task_runtime_topo_order(order, TASK_ID_COUNT) == OWL_ERR_DEP, "topo_order -> ERR_DEP");
    CHECK(task_runtime_start_all(&res) == OWL_ERR_DEP, "start_all -> ERR_DEP");
    CHECK(res.error == OWL_ERR_DEP && res.failed_id == TASK_ID_ALGORITHM,
          "result records failed dependent task (AlgorithmTask)");
    CHECK(res.started == 0 && res.rolled_back == 0, "no task started on dependency failure");
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        if (i == TASK_ID_SENSOR) continue;
        if (task_get_state(task_config_name((task_id_t)i), &st) != OWL_OK ||
            st != TASK_STATE_CREATED) {
            all_created = 0;
        }
    }
    CHECK(all_created, "all remaining tasks stay CREATED");
    end_group();

    /* 无依赖任务子集单独注册应校验通过 */
    begin_group();
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default dependency table (subset)");
    {
        const task_id_t indep[3] = { TASK_ID_INPUT, TASK_ID_SCHEDULER, TASK_ID_MONITOR };
        int k;
        for (k = 0; k < 3; k++) {
            const task_desc_t *d = task_config_get(indep[k]);
            CHECK(d != NULL && task_register(d) > 0, "register independent task");
        }
    }
    CHECK(task_runtime_deps_validate() == OWL_OK, "independent subset validates OK");
    CHECK(task_runtime_topo_order(order, TASK_ID_COUNT) == 3, "topo order returns 3 for subset");
    CHECK(order[0] == TASK_ID_INPUT && order[1] == TASK_ID_SCHEDULER && order[2] == TASK_ID_MONITOR,
          "independent subset order stable by task ID");
    end_group();
}

/* ---------------- T04 循环依赖 ---------------- */

static void test_04_cycle(void)
{
    task_runtime_start_result_t res;
    task_id_t order[TASK_ID_COUNT];
    task_state_t st;
    int i, all_created = 1;

    printf("[T04] cycle detection\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");

    CHECK(task_runtime_dep_add(TASK_ID_SENSOR, TASK_ID_SENSOR) == OWL_ERR_PARAM,
          "self dependency rejected");
    CHECK(task_runtime_dep_add(TASK_ID_NONE, TASK_ID_SENSOR) == OWL_ERR_PARAM,
          "invalid task id rejected");
    CHECK(task_runtime_dep_add(TASK_ID_SENSOR, (task_id_t)10) == OWL_ERR_PARAM,
          "invalid dependency id rejected");

    CHECK(task_runtime_deps_reset() == OWL_OK, "reset deps");
    CHECK(task_runtime_dep_add(TASK_ID_SENSOR, TASK_ID_NETWORK) == OWL_OK, "add Sensor depends Network");
    CHECK(task_runtime_dep_add(TASK_ID_NETWORK, TASK_ID_SENSOR) == OWL_OK, "add Network depends Sensor");
    CHECK(task_runtime_dep_add(TASK_ID_NETWORK, TASK_ID_SENSOR) == OWL_OK, "duplicate dep add is idempotent");
    CHECK(task_runtime_deps_validate() == OWL_ERR_CYCLE, "2-node cycle -> ERR_CYCLE");
    CHECK(task_runtime_topo_order(order, TASK_ID_COUNT) == OWL_ERR_CYCLE, "topo_order -> ERR_CYCLE");
    CHECK(task_runtime_start_all(&res) == OWL_ERR_CYCLE, "start_all -> ERR_CYCLE");
    CHECK(res.error == OWL_ERR_CYCLE && res.started == 0 && res.rolled_back == 0,
          "result records cycle, no task started");
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        if (task_get_state(task_config_name((task_id_t)i), &st) != OWL_OK ||
            st != TASK_STATE_CREATED) {
            all_created = 0;
        }
    }
    CHECK(all_created, "all tasks stay CREATED on cycle");

    CHECK(task_runtime_deps_reset() == OWL_OK, "reset deps for 3-node cycle");
    CHECK(task_runtime_dep_add(TASK_ID_SENSOR, TASK_ID_OLED) == OWL_OK, "add Sensor depends OLED");
    CHECK(task_runtime_dep_add(TASK_ID_OLED, TASK_ID_TFT) == OWL_OK, "add OLED depends TFT");
    CHECK(task_runtime_dep_add(TASK_ID_TFT, TASK_ID_SENSOR) == OWL_OK, "add TFT depends Sensor");
    CHECK(task_runtime_deps_validate() == OWL_ERR_CYCLE, "3-node cycle -> ERR_CYCLE");
    CHECK(task_runtime_start_all(&res) == OWL_ERR_CYCLE, "start_all 3-node -> ERR_CYCLE");
    CHECK(res.started == 0, "no task started on 3-node cycle");

    CHECK(task_runtime_deps_reset() == OWL_OK, "reset deps for valid DAG");
    CHECK(task_runtime_dep_add(TASK_ID_ALGORITHM, TASK_ID_SENSOR) == OWL_OK, "add valid DAG edge");
    CHECK(task_runtime_deps_validate() == OWL_OK, "acyclic DAG validates OK");
    end_group();
}

/* ---------------- T05 拓扑排序 ---------------- */

static void test_05_topo(void)
{
    task_id_t order1[TASK_ID_COUNT];
    task_id_t order2[TASK_ID_COUNT];
    int n;

    printf("[T05] topological order correctness and determinism\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default deps");

    n = task_runtime_topo_order(order1, TASK_ID_COUNT);
    CHECK(n == TASK_ID_COUNT, "topo order returns 9");
    CHECK(task_runtime_topo_order(order2, TASK_ID_COUNT) == TASK_ID_COUNT, "second topo call returns 9");
    CHECK(memcmp(order1, order2, sizeof(order1)) == 0, "topo order is deterministic");

    CHECK(order_pos(order1, n, TASK_ID_SENSOR) < order_pos(order1, n, TASK_ID_ALGORITHM),
          "default deps: Sensor before Algorithm");
    CHECK(order_pos(order1, n, TASK_ID_ALGORITHM) < order_pos(order1, n, TASK_ID_GIMBAL),
          "default deps: Algorithm before Gimbal");
    CHECK(order_pos(order1, n, TASK_ID_ALGORITHM) < order_pos(order1, n, TASK_ID_OLED),
          "default deps: Algorithm before OLED");
    CHECK(order_pos(order1, n, TASK_ID_ALGORITHM) < order_pos(order1, n, TASK_ID_TFT),
          "default deps: Algorithm before TFT");
    CHECK(order_pos(order1, n, TASK_ID_ALGORITHM) < order_pos(order1, n, TASK_ID_NETWORK),
          "default deps: Algorithm before Network");

    /* 自定义 DAG：低 ID 依赖高 ID，验证不是简单按 ID 排序 */
    CHECK(task_runtime_deps_reset() == OWL_OK, "reset deps");
    CHECK(task_runtime_dep_add(TASK_ID_SENSOR, TASK_ID_MONITOR) == OWL_OK, "Sensor depends Monitor");
    CHECK(task_runtime_dep_add(TASK_ID_INPUT, TASK_ID_SENSOR) == OWL_OK, "Input depends Sensor");
    n = task_runtime_topo_order(order1, TASK_ID_COUNT);
    CHECK(n == TASK_ID_COUNT, "custom DAG topo returns 9");
    CHECK(order_pos(order1, n, TASK_ID_MONITOR) < order_pos(order1, n, TASK_ID_SENSOR),
          "dependency wins over task ID: Monitor before Sensor");
    CHECK(order_pos(order1, n, TASK_ID_SENSOR) < order_pos(order1, n, TASK_ID_INPUT),
          "custom DAG: Sensor before Input");

    /* 未注册任务不参与拓扑 */
    CHECK(task_unregister("TFTTask") == OWL_OK, "unregister TFTTask");
    n = task_runtime_topo_order(order1, TASK_ID_COUNT);
    CHECK(n == TASK_ID_COUNT - 1, "topo excludes unregistered task");
    CHECK(order_pos(order1, n, TASK_ID_TFT) < 0, "TFTTask absent from topo order");
    CHECK(task_runtime_topo_order(order1, 2) == OWL_ERR_PARAM, "topo order buffer too small -> PARAM");
    CHECK(task_runtime_topo_order(NULL, TASK_ID_COUNT) == OWL_ERR_PARAM, "topo order NULL -> PARAM");
    end_group();
}

/* ---------------- T06 按依赖顺序启动 ---------------- */

static void test_06_start_order(void)
{
    task_runtime_start_result_t res;
    task_runtime_stop_result_t sres;
    int i, ok = 1;

    printf("[T06] start in dependency order (event verified)\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default deps");
    task_runtime_set_event_hook(evt_hook, NULL);
    evt_reset();

    CHECK(task_runtime_start_all(&res) == OWL_OK, "start_all OK");
    CHECK(res.started == TASK_ID_COUNT, "started == 9");
    CHECK(res.failed_id == 0 && res.error == OWL_OK && res.rolled_back == 0,
          "result clean on success");

    for (i = 1; i <= TASK_ID_COUNT; i++) {
        if (!wait_state(task_config_name((task_id_t)i), TASK_STATE_RUNNING, 2000)) ok = 0;
    }
    CHECK(ok, "all nine tasks reach RUNNING");
    task_runtime_set_event_hook(NULL, NULL);

    CHECK(evt_count(TASK_RUNTIME_EVT_START_BEGIN) == TASK_ID_COUNT, "9 START_BEGIN events");
    CHECK(evt_count(TASK_RUNTIME_EVT_START_OK) == TASK_ID_COUNT, "9 START_OK events");
    CHECK(evt_count(TASK_RUNTIME_EVT_START_FAIL) == 0, "no START_FAIL events");
    CHECK(evt_count(TASK_RUNTIME_EVT_ROLLBACK_BEGIN) == 0 &&
          evt_count(TASK_RUNTIME_EVT_STOP_BEGIN) == 0, "no rollback/stop events");

    CHECK(evt_before(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_SENSOR, TASK_ID_ALGORITHM),
          "START order: Sensor prior to Algorithm");
    CHECK(evt_before(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_ALGORITHM, TASK_ID_GIMBAL),
          "START order: Algorithm prior to Gimbal");
    CHECK(evt_before(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_ALGORITHM, TASK_ID_OLED),
          "START order: Algorithm prior to OLED");
    CHECK(evt_before(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_ALGORITHM, TASK_ID_TFT),
          "START order: Algorithm prior to TFT");
    CHECK(evt_before(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_ALGORITHM, TASK_ID_NETWORK),
          "START order: Algorithm prior to Network");

    CHECK(task_runtime_stop_all(&sres) == OWL_OK && sres.stopped == TASK_ID_COUNT,
          "cleanup stop_all stops 9");
    end_group();
}

/* ---------------- T07 启动失败记录与回滚 ---------------- */

static void test_07_rollback(void)
{
    const task_id_t expect_started[4]  = { TASK_ID_ALGORITHM, TASK_ID_GIMBAL, TASK_ID_OLED, TASK_ID_TFT };
    const task_id_t expect_rollback[4] = { TASK_ID_TFT, TASK_ID_OLED, TASK_ID_GIMBAL, TASK_ID_ALGORITHM };
    task_runtime_start_result_t res;
    task_runtime_start_result_t res2;
    task_runtime_stop_result_t sres;
    task_state_t st;
    int i, ok = 1;

    printf("[T07] start failure record and rollback (this-call only, reverse order)\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default deps");

    /* 预先单独启动 SensorTask：start_all 应跳过它，失败回滚时不得停止它 */
    CHECK(task_start("SensorTask") == OWL_OK, "pre-start SensorTask");
    CHECK(wait_state("SensorTask", TASK_STATE_RUNNING, 2000), "SensorTask RUNNING before start_all");

    task_runtime_set_event_hook(evt_hook, NULL);
    evt_reset();
    g_fault_task = TASK_ID_INPUT;
    g_fault_rc   = OWL_ERR_STATE;
    task_runtime_set_fault_hook(fault_hook, NULL);

    CHECK(task_runtime_start_all(&res) == OWL_ERR_STATE, "start_all returns injected error");
    CHECK(res.failed_id == TASK_ID_INPUT, "failed_id == InputTask (ID 6)");
    CHECK(res.error == OWL_ERR_STATE, "result error code recorded");
    CHECK(res.started == 4, "started == 4 before failure");
    CHECK(res.rolled_back == 4, "rolled_back == 4");

    task_runtime_set_fault_hook(NULL, NULL);
    task_runtime_set_event_hook(NULL, NULL);

    /* 本次启动顺序：Algorithm, Gimbal, OLED, TFT */
    ok = 1;
    for (i = 0; i < 4; i++) {
        if (evt_nth_id(TASK_RUNTIME_EVT_START_OK, i) != (int)expect_started[i]) ok = 0;
    }
    CHECK(ok, "this-call START_OK order = Algorithm,Gimbal,OLED,TFT");
    CHECK(evt_nth_id(TASK_RUNTIME_EVT_START_OK, 4) == -1, "no START_OK after failure");
    CHECK(evt_index(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_SENSOR, 0) < 0,
          "pre-running SensorTask skipped (no START event)");
    CHECK(evt_index(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_INPUT, 0) >= 0 &&
          evt_index(TASK_RUNTIME_EVT_START_FAIL, TASK_ID_INPUT, 0) >= 0,
          "InputTask attempt/fail events recorded");
    CHECK(evt_index(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_NETWORK, 0) < 0 &&
          evt_index(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_SCHEDULER, 0) < 0 &&
          evt_index(TASK_RUNTIME_EVT_START_BEGIN, TASK_ID_MONITOR, 0) < 0,
          "tasks after failure are not attempted");

    /* 回滚顺序 = 本次启动顺序的逆序 */
    ok = 1;
    for (i = 0; i < 4; i++) {
        if (evt_nth_id(TASK_RUNTIME_EVT_ROLLBACK_BEGIN, i) != (int)expect_rollback[i]) ok = 0;
        if (evt_nth_id(TASK_RUNTIME_EVT_ROLLBACK_OK, i) != (int)expect_rollback[i]) ok = 0;
    }
    CHECK(ok, "ROLLBACK order = reverse of this-call start order (TFT,OLED,Gimbal,Algorithm)");
    CHECK(evt_count(TASK_RUNTIME_EVT_ROLLBACK_BEGIN) == 4, "exactly 4 rollback operations");
    CHECK(evt_index(TASK_RUNTIME_EVT_ROLLBACK_BEGIN, TASK_ID_SENSOR, 0) < 0,
          "pre-running SensorTask not rolled back");

    CHECK(task_get_state("SensorTask", &st) == OWL_OK && st == TASK_STATE_RUNNING,
          "pre-running SensorTask stays RUNNING");
    ok = 1;
    for (i = 0; i < 4; i++) {
        if (task_get_state(task_config_name(expect_started[i]), &st) != OWL_OK ||
            st != TASK_STATE_STOPPED) {
            ok = 0;
        }
    }
    CHECK(ok, "rolled-back tasks are STOPPED");
    CHECK(task_get_state("InputTask", &st) == OWL_OK && st == TASK_STATE_CREATED,
          "failed InputTask stays CREATED (fault injected before task_start)");
    CHECK(task_get_state("NetworkTask", &st) == OWL_OK && st == TASK_STATE_CREATED,
          "subsequent NetworkTask stays CREATED");

    /* 清除故障后重新启动：只启动剩余 8 个，Sensor 保持运行 */
    CHECK(task_runtime_start_all(&res2) == OWL_OK, "restart after rollback OK");
    CHECK(res2.started == 8 && res2.rolled_back == 0 && res2.error == OWL_OK,
          "restart starts 8 remaining tasks");
    ok = 1;
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        if (!wait_state(task_config_name((task_id_t)i), TASK_STATE_RUNNING, 2000)) ok = 0;
    }
    CHECK(ok, "all nine tasks RUNNING after recovery");

    CHECK(task_runtime_stop_all(&sres) == OWL_OK && sres.stopped == TASK_ID_COUNT,
          "cleanup stop_all stops 9");
    end_group();
}

/* ---------------- T08 按依赖逆序停止 ---------------- */

static void test_08_stop_order(void)
{
    task_runtime_start_result_t res;
    task_runtime_stop_result_t sres;
    task_id_t topo[TASK_ID_COUNT];
    int n, i, ok = 1;

    printf("[T08] stop in reverse dependency order (event verified)\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default deps");
    CHECK(task_runtime_start_all(&res) == OWL_OK && res.started == TASK_ID_COUNT,
          "start_all starts 9");
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        if (!wait_state(task_config_name((task_id_t)i), TASK_STATE_RUNNING, 2000)) ok = 0;
    }
    CHECK(ok, "all nine tasks RUNNING before stop");

    n = task_runtime_topo_order(topo, TASK_ID_COUNT);
    CHECK(n == TASK_ID_COUNT, "topo order available for reverse check");

    task_runtime_set_event_hook(evt_hook, NULL);
    evt_reset();
    CHECK(task_runtime_stop_all(&sres) == OWL_OK, "stop_all OK");
    task_runtime_set_event_hook(NULL, NULL);
    CHECK(sres.stopped == TASK_ID_COUNT && sres.failed_id == 0 && sres.error == OWL_OK,
          "stopped == 9, no failure");

    CHECK(evt_count(TASK_RUNTIME_EVT_STOP_BEGIN) == TASK_ID_COUNT, "9 STOP_BEGIN events");
    CHECK(evt_count(TASK_RUNTIME_EVT_STOP_OK) == TASK_ID_COUNT, "9 STOP_OK events");

    ok = 1;
    for (i = 0; i < TASK_ID_COUNT; i++) {
        task_id_t want = topo[TASK_ID_COUNT - 1 - i];
        if (evt_nth_id(TASK_RUNTIME_EVT_STOP_BEGIN, i) != (int)want) ok = 0;
        if (evt_nth_id(TASK_RUNTIME_EVT_STOP_OK, i) != (int)want) ok = 0;
    }
    CHECK(ok, "STOP order is exact reverse of topo order");
    CHECK(evt_before(TASK_RUNTIME_EVT_STOP_BEGIN, TASK_ID_ALGORITHM, TASK_ID_SENSOR),
          "Algorithm stops before Sensor");
    CHECK(evt_before(TASK_RUNTIME_EVT_STOP_BEGIN, TASK_ID_GIMBAL, TASK_ID_ALGORITHM) &&
          evt_before(TASK_RUNTIME_EVT_STOP_BEGIN, TASK_ID_OLED, TASK_ID_ALGORITHM) &&
          evt_before(TASK_RUNTIME_EVT_STOP_BEGIN, TASK_ID_TFT, TASK_ID_ALGORITHM) &&
          evt_before(TASK_RUNTIME_EVT_STOP_BEGIN, TASK_ID_NETWORK, TASK_ID_ALGORITHM),
          "dependents stop before Algorithm");

    ok = 1;
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        task_state_t st;
        if (task_get_state(task_config_name((task_id_t)i), &st) != OWL_OK ||
            st != TASK_STATE_STOPPED) {
            ok = 0;
        }
    }
    CHECK(ok, "all nine tasks STOPPED after stop_all");

    evt_reset();
    CHECK(task_runtime_start_all(&res) == OWL_OK && res.started == TASK_ID_COUNT,
          "restart all after stop OK");
    CHECK(task_runtime_stop_all(&sres) == OWL_OK && sres.stopped == TASK_ID_COUNT,
          "stop again OK");
    end_group();
}

/* ---------------- T09 多任务并发运行 ---------------- */

static void test_09_concurrent(void)
{
    task_runtime_start_result_t res;
    task_runtime_stop_result_t sres;
    task_status_t status;
    task_state_t st;
    int i, ok;

    printf("[T09] multi-task concurrent execution\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default deps");
    CHECK(task_runtime_start_all(&res) == OWL_OK && res.started == TASK_ID_COUNT,
          "start_all starts 9");

    ok = 1;
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        if (!wait_run_count(task_config_name((task_id_t)i), 1, 2000)) ok = 0;
    }
    CHECK(ok, "all nine task entries executed (run_count >= 1)");
    CHECK(wait_run_count("SchedulerTask", 3, 2000),
          "periodic execution continues: SchedulerTask run_count >= 3");

    ok = 1;
    for (i = 1; i <= TASK_ID_COUNT; i++) {
        const task_desc_t *d = task_config_get((task_id_t)i);
        if (task_query_status(d->name, &status) != OWL_OK) { ok = 0; continue; }
        if (task_get_state(d->name, &st) != OWL_OK || st != TASK_STATE_RUNNING) ok = 0;
        if (status.run_count < 1) ok = 0;
        if (status.task_id != (uint16_t)task_config_manager_id((task_id_t)i)) ok = 0;
        if (strcmp(status.name, d->name) != 0) ok = 0;
        if (status.priority != d->priority || status.stack_bytes != d->stack_bytes ||
            status.period_ms != d->period_ms || status.deadline_ms != d->deadline_ms) ok = 0;
        if (status.last_error != 0) ok = 0;
    }
    CHECK(ok, "all nine RUNNING and status fields match config");

    CHECK(task_runtime_stop_all(&sres) == OWL_OK && sres.stopped == TASK_ID_COUNT,
          "stop_all stops 9");
    CHECK(g_evt_n == 0, "event hook disabled: no events recorded, runtime unaffected");
    end_group();
}

/* ---------------- T10 重复启动/停止与边界 ---------------- */

static void test_10_repeat(void)
{
    task_runtime_start_result_t res;
    task_runtime_stop_result_t sres;
    task_status_t status_before, status_after;
    task_state_t st;

    printf("[T10] repeated start/stop idempotence and boundaries\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default deps");
    CHECK(task_runtime_start_all(&res) == OWL_OK && res.started == TASK_ID_COUNT,
          "initial start_all starts 9");
    CHECK(wait_run_count("SchedulerTask", 2, 2000), "SchedulerTask running (run_count >= 2)");
    CHECK(task_query_status("SchedulerTask", &status_before) == OWL_OK,
          "status queried before repeated start_all");

    task_runtime_set_event_hook(evt_hook, NULL);
    evt_reset();
    CHECK(task_runtime_start_all(&res) == OWL_OK, "repeated start_all returns OK");
    task_runtime_set_event_hook(NULL, NULL);
    CHECK(res.started == 0 && res.failed_id == 0 && res.error == OWL_OK && res.rolled_back == 0,
          "repeated start_all starts nothing, no rollback");
    CHECK(evt_count(TASK_RUNTIME_EVT_START_BEGIN) == 0 &&
          evt_count(TASK_RUNTIME_EVT_STOP_BEGIN) == 0 &&
          evt_count(TASK_RUNTIME_EVT_ROLLBACK_BEGIN) == 0,
          "repeated start_all emits no start/stop/rollback events");

    CHECK(task_query_status("SchedulerTask", &status_after) == OWL_OK,
          "status queried after repeated start_all");
    CHECK(status_after.run_count >= status_before.run_count &&
          status_after.start_time_ms == status_before.start_time_ms,
          "no duplicate thread: start_time unchanged and run_count not reset");
    CHECK(task_start("SensorTask") == OWL_ERR_STATE, "task_start on running task -> ERR_STATE");

    CHECK(task_stop("SensorTask") == OWL_OK, "stop SensorTask OK");
    CHECK(task_get_state("SensorTask", &st) == OWL_OK && st == TASK_STATE_STOPPED,
          "SensorTask STOPPED");
    CHECK(task_stop("SensorTask") == OWL_OK, "repeated task_stop on STOPPED is idempotent OK");

    CHECK(task_runtime_stop_all(&sres) == OWL_OK, "stop_all remaining tasks OK");
    CHECK(sres.stopped == TASK_ID_COUNT - 1, "stopped == 8 (SensorTask already stopped)");
    CHECK(task_runtime_stop_all(&sres) == OWL_OK && sres.stopped == 0,
          "repeated stop_all stops 0");

    CHECK(task_start("SensorTask") == OWL_OK, "restart single STOPPED task OK");
    CHECK(wait_state("SensorTask", TASK_STATE_RUNNING, 2000), "restarted SensorTask RUNNING");
    CHECK(task_runtime_stop_all(&sres) == OWL_OK && sres.stopped == 1,
          "stop_all stops the restarted task");
    end_group();
}

/* ---------------- T11 运行中注销与停止边界 ---------------- */

static void test_11_unregister_running(void)
{
    task_runtime_start_result_t res;
    task_runtime_stop_result_t sres;
    task_state_t st;
    int before;

    printf("[T11] unregister running task and stop boundaries\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default deps");
    CHECK(task_runtime_start_all(&res) == OWL_OK && res.started == TASK_ID_COUNT,
          "start_all starts 9");
    CHECK(wait_state("SensorTask", TASK_STATE_RUNNING, 2000), "SensorTask RUNNING");

    before = task_count();
    CHECK(task_unregister("SensorTask") == OWL_OK, "unregister RUNNING SensorTask OK");
    CHECK(task_count() == before - 1, "task_count decremented after unregister");
    CHECK(task_get_state("SensorTask", &st) == OWL_ERR_PARAM,
          "unregistered task no longer found");
    CHECK(task_config_manager_id(TASK_ID_SENSOR) == OWL_ERR_STATE,
          "config manager id cleared for unregistered task");
    CHECK(task_runtime_dep_check(TASK_ID_ALGORITHM) == OWL_ERR_DEP,
          "Algorithm dependency unsatisfied after Sensor removal");
    CHECK(task_runtime_deps_validate() == OWL_ERR_DEP,
          "dependency completeness fails after Sensor removal");

    CHECK(task_runtime_stop_all(&sres) == OWL_ERR_DEP,
          "stop_all reports dependency error before stopping anything");
    CHECK(sres.error == OWL_ERR_DEP && sres.failed_id == TASK_ID_ALGORITHM && sres.stopped == 0,
          "stop_all result records failure and stops nothing");
    CHECK(task_get_state("AlgorithmTask", &st) == OWL_OK && st == TASK_STATE_RUNNING,
          "tasks untouched when stop validation fails");

    /* 重新注册 SensorTask 后依赖恢复，全部停止 */
    {
        const task_desc_t *d = task_config_get(TASK_ID_SENSOR);
        CHECK(d != NULL && task_register(d) > 0, "re-register SensorTask from config");
    }
    CHECK(task_runtime_deps_validate() == OWL_OK, "dependency table valid after re-register");
    CHECK(task_start("SensorTask") == OWL_OK &&
          wait_state("SensorTask", TASK_STATE_RUNNING, 2000), "re-registered SensorTask RUNNING");
    CHECK(task_runtime_stop_all(&sres) == OWL_OK && sres.stopped == 9,
          "stop_all stops all 9 after re-register");
    CHECK(task_unregister("not_exist") == OWL_ERR_PARAM, "unregister missing task -> PARAM");
    end_group();
}

/* ---------------- T12 多轮启停稳定性 ---------------- */

static void test_12_multiround(void)
{
    task_runtime_start_result_t res;
    task_runtime_stop_result_t sres;
    int round, i;
    int all_round_ok = 1;

    printf("[T12] multi-round start/stop stability and resource release\n");
    begin_group();
    CHECK(register_all_ok(), "register nine tasks");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "load default deps");

    for (round = 0; round < 10; round++) {
        task_state_t st;
        int ok = 1;

        if (task_runtime_start_all(&res) != OWL_OK || res.started != TASK_ID_COUNT) ok = 0;
        for (i = 1; i <= TASK_ID_COUNT; i++) {
            if (!wait_state(task_config_name((task_id_t)i), TASK_STATE_RUNNING, 2000)) ok = 0;
        }
        if (task_runtime_stop_all(&sres) != OWL_OK || sres.stopped != TASK_ID_COUNT) ok = 0;
        for (i = 1; i <= TASK_ID_COUNT; i++) {
            if (task_get_state(task_config_name((task_id_t)i), &st) != OWL_OK ||
                st != TASK_STATE_STOPPED) {
                ok = 0;
            }
        }
        if (task_count() != TASK_ID_COUNT) ok = 0;
        if (!ok) all_round_ok = 0;
    }
    CHECK(all_round_ok, "10 rounds start_all(9)/stop_all(9), all STOPPED, count stays 9");

    end_group();
    begin_group();
    CHECK(register_all_ok(), "re-init + register_all OK after deinit");
    CHECK(task_count() == TASK_ID_COUNT, "task_count == 9 after re-init");
    CHECK(task_runtime_deps_load_default() == OWL_OK, "deps reload OK after re-init");
    CHECK(task_runtime_start_all(&res) == OWL_OK && res.started == TASK_ID_COUNT,
          "start_all OK after re-init");
    CHECK(task_runtime_stop_all(&sres) == OWL_OK && sres.stopped == TASK_ID_COUNT,
          "stop_all OK after re-init");
    end_group();
}

int main(void)
{
    printf("=== test_task_runtime ===\n");
    test_01_config();
    test_02_register();
    test_03_dependency_missing();
    test_04_cycle();
    test_05_topo();
    test_06_start_order();
    test_07_rollback();
    test_08_stop_order();
    test_09_concurrent();
    test_10_repeat();
    test_11_unregister_running();
    test_12_multiround();

    if (g_fail == 0) {
        printf("=== ALL PASS ===\n");
        return 0;
    }
    printf("=== %d FAILED ===\n", g_fail);
    return 1;
}

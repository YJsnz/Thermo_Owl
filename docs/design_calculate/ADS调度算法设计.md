# Thermo_Owl ADS 调度算法设计

本文档定义 ADS（**Adaptive Deadline-budget Scheduling，自适应截止时间-预算调度**）算法。ADS 不是"改个名字的普通优先级调度器"，而是一套由 **任务释放 → 截止时间排序 → 预算分配 → 分片许可 → 过载反馈** 五个环节构成的闭环调度机制。本文件给出规则与数据模型，具体编码按 **M2** 分三批实现（第一批核心与纯逻辑，内部按 M2-1A/1B/1C/1D 实施；第二批真实执行层；第三批仿真器与对照实验），架构、统计口径（`docs/M2_ADS技术架构设计.md §5.5`）、PREEMPT 语义（同文档 §5.6）与分批范围见 `docs/M2_ADS技术架构设计.md`（v1.2，项目负责人已确认 Q1/Q2/Q4 定稿）。

---

## 1. 设计动机

九线程框架运行在资源受限的 Hi3861 上，任务集具有三个现实特征：

1. **周期性 + 软实时**：多数任务按周期释放，超时不一定致命，但关键任务（融合、温度采集）必须尽量满足截止时间。
2. **执行时间不确定**：滤波、显示、通信的实际耗时随数据规模和通信状态波动，静态优先级/纯 EDF 在突发时会连锁崩溃。
3. **会过载**：采样率提升、显示刷新加快或通信拥塞时，总利用率可超过 1，必须能优雅降级而非整体失控。

纯 EDF 在过载下存在"多米诺效应"（一个任务超时导致后续全部错过截止时间）；纯固定优先级无法利用动态截止时间信息。ADS 的目标是：**以 EDF 为排序基座，叠加预算隔离与分片准入防止单任务拖垮系统，再用过载反馈做自适应降级。**

---

## 2. 任务与作业模型

### 2.1 任务静态属性

| 符号 | 含义 |
| --- | --- |
| `P_i` | 任务 i 的周期 |
| `D_i` | 相对截止时间（本设计取 `D_i = P_i`，即隐含截止） |
| `B_i` | 每周期执行预算（最大可执行时间） |
| `prio_i` | 固定优先级（0~31，越大越高，作为同截止时间的次序依据与降级基准） |
| `crit_i` | 关键度（HIGH / MID / LOW，过载降级时保护高关键度） |

### 2.2 作业（Job）

任务每释放一次产生一个作业：

```c
typedef struct {
    uint16_t task_id;
    uint32_t release_ms;      /* 释放时刻 r */
    uint32_t deadline_ms;     /* 绝对截止 d = r + D_i */
    uint32_t budget_ms;       /* 本作业可用预算（可被反馈调整）*/
    uint32_t executed_ms;     /* 已执行累计 */
    uint8_t  criticality;     /* 继承任务关键度 */
    uint8_t  state;           /* READY / RUNNING / DONE / DROPPED / OVERRUN */
} job_t;
```

- **相对截止时间** `D_i`、**预算** `B_i` 为设计期常量；
- **绝对截止时间** `d = r + D_i` 在释放时计算；
- **本次预算** 可在过载反馈中被压缩（见 §6）。

---

## 3. 调度五环节（核心）

### 3.1 环节一：任务释放（Release）

- **周期任务**：在 `r = k·P_i`（k=0,1,2,…）释放作业，写入就绪队列；若上一作业未完成且仍存在同任务作业，则按策略处理（本设计：软实时任务允许积压上限 1，超过则旧作业转 `DROPPED`，按 M2 文档 §5.5 同时计 `miss_jobs+1`、`dropped_jobs+1`，发 `MISS`）。
- **事件任务**（按键、异常告警）：由事件触发，一次性释放，`D` 与 `B` 由事件类型给定（M2 第一批仅周期任务进入 ADS 核心，事件任务后续再纳入）。
- 释放时若系统处于过载（§6），**准入可能被拒绝**：ADS `suppressed` 状态下新释放的 `LOW` 作业转 `DROPPED`（准入拒绝），按 M2 文档 §5.5 计 `miss_jobs+1`、`dropped_jobs+1`，事件顺序为先 `RELEASE` 后 `MISS`；`HIGH`/`MID` 不被拒绝。
- **统计口径（定稿，M2 文档 §5.5）**：作业释放时窗口 `total_jobs+1`；终态计数在终态发生的窗口计入；每个作业每个计数器最多 +1；`miss_jobs` 包含 `DROPPED` 与 `OVERRUN`（`dropped_jobs ⊂ miss_jobs`、`overrun_jobs ⊂ miss_jobs`，dropped 与 overrun 互斥），完整六种情形统计表见 M2 文档 §5.5；`miss_rate_pm = floor(miss_jobs*1000/total_jobs)`（`uint64_t`）。

> 释放 = 产生 `job_t` 并尝试入队；它是"预算分配"和"截止时间排序"的输入。

### 3.2 环节二：截止时间排序（Deadline Ordering）

- 就绪队列按 **绝对截止时间升序** 排列（EDF 基座）。
- 截止时间相同则按 **关键度高者优先 → 固定优先级高者优先 → 先释放者优先** 三级次序决出。
- 实现：固定容量**最小堆**（按 `(deadline_ms↑, criticality↓, priority↓, release_ms↑, job_id↑)` 比较），`push/pop` 均 O(log n)，n ≤ MAX_TASKS；各策略排序键统一定义见 M2 文档 §6.3。
- 硬实时任务若已过绝对截止时间（`now >= deadline` 且未终态），出队/选作业前清理时直接转 `DROPPED` 并发 `MISS`（按 M2 §5.5 计 `miss_jobs+1`、`dropped_jobs+1`），不占用执行。

### 3.3 环节三：预算分配（Budget Allocation）

- 每个作业初始预算 `budget_ms = B_i`（任务配置值）。
- 运行中累加 `executed_ms`；当 `executed_ms ≥ budget_ms` 时：
  - 作业转终态 `OVERRUN`，本周期不再调度（防止单个长任务独占 CPU）；按 M2 §5.5 计 `miss_jobs+1`、`overrun_jobs+1`，**不计 `dropped_jobs`**，发 `OVERRUN`（不再发 `MISS`/`COMPLETE`），终态不可被 `on_job_complete` 覆盖；
  - 若任务为软实时，剩余工作顺延到下一周期（相当于"预算耗尽即封顶"）；
  - `overrun_jobs` 供反馈计算超预算率；每个作业每个计数器最多 +1。
- 说明：M2 第一批不实现帧合并/中间帧丢弃，故不产生对应计数（M2 文档 §5.5 注）。
- **带宽约束**：任务的请求带宽 `bw_i = B_i / P_i`，要求 `Σ bw_i ≤ 1`（可调度必要条件）。反馈调整后需重新满足该约束（见 §6）。
- 预算来源：**静态配置** + **过载反馈动态压缩**。

> 预算 = 给每个作业设"执行上限"，是 EDF 之上防止长任务拖垮系统的隔离手段（借鉴 CBS/Constant Bandwidth Server 思想）。

### 3.4 环节四：分片许可（Slice Admission）

时间被离散为**调度分片** `quantum`（默认 = 1 个逻辑 tick，可配 1~5 ms）。**每个分片起点**做准入判断：

```
候选作业 c = 就绪队列按 EDF 次序取出第一个
许可条件（全部满足才放行）：
  1) c.executed_ms < c.budget_ms        预算未耗尽
  2) now_ms < c.deadline_ms            未过绝对截止时间（硬任务超时→丢弃）
  3) c 未被过载控制标记为「暂停」        非过载抑制对象
放行时长 = min( quantum,
               c.budget_ms - c.executed_ms,     // 剩余预算
               下一个释放事件时刻 - now_ms )     // 避免跨释放点计算
```

- **分片许可** 决定"这一小片时间准给谁、给多长"，是 ADS 相对纯 EDF 的关键区别：EDF 只说"谁最先截止"，ADS 还判断"此刻是否值得放行、放行多久"。
- 分片到期或预算耗尽即让出 CPU，重新回到环节二排序。
- 时间片轮转只作为**同截止时间/防饿死**的补充，不主导决策。
- **适用路径说明（定稿，见 M2 §5.6/§10）**：上述 `quantum` 分片与“分片到期让出”用于**离散事件仿真器**（M2 第三批）；仿真路径中分片到期/重选其他作业且被换下作业仍 `RUNNING` 时产生**逻辑 `PREEMPT`**。**真实执行层**（M2 第二批）受 `task_entry_t` 整函数入口限制，一次 `entry` 调用必须完整返回，**永不产生 `PREEMPT`**，也不宣称函数中途抢占；真实层作业之间的切换仅体现为 `START` 与 `context_switches`。

### 3.5 环节五：过载反馈（Overload Feedback）

系统周期性（每 `feedback_window_ms`，默认 200 ms）采集统计量（当前反馈窗口计数，完整口径见 M2 文档 §5.5）：

| 指标 | 计算 |
| --- | --- |
| 系统利用率 `U` | `Σ floor(B_i^adj * 1000 / P_i^adj) / 1000`（核心以 `utilization_pm = Σ floor(B_i*1000/P_i)` 表示，`uint64_t` 运算） |
| 截止期错失率 `miss_rate` | `miss_jobs / total_jobs`（当前窗口；`miss_jobs` 含 DROPPED 与 OVERRUN） |
| 超预算率 `overrun_rate` | `overrun_jobs / total_jobs`（当前窗口） |
| 平均就绪队列长度 `q_len` | 窗口平均值（`load_stats_t.avg_ready_q_x100` / 100） |

**过载判定**：`utilization_pm > 1000`（`U > 1`）或 `miss_rate_pm > miss_th_pm`（默认 50 = 0.05）或 `ready_q_len > queue_th`（默认 8）。

**反馈动作（按关键度分级；M2 第一批实现 1、3、4，动作 2 帧合并暂不实现）**：

1. **压缩非关键任务预算/周期**：对 `CRIT_LOW` 任务按 priority 升序压缩预算并放大周期（`alpha_pct=70`、`beta_pct=150`，整数公式与上下限见 §6 与 M2 文档 §5.2），释放带宽给关键任务；使 `Σ(B_eff/P_eff) > 1` 时停止本窗口后续压缩；
2. **合并/降频显示类作业**：`t_tft`、`t_oled` 这类“刷新类”任务在过载时合并多次刷新（丢弃中间帧）——**M2 第一批不实现**，帧标识/合并归属待业务确认（M2 文档 §18 Q10）；
3. **丢弃低价值作业（准入拒绝）**：过载判定成立时对全部 `CRIT_LOW` 置抑制标记 `suppressed`；抑制期间该任务的新释放作业在 `on_release` 直接准入拒绝（`DROPPED`，按 M2 §5.5 计 `miss_jobs+1`、`dropped_jobs+1`，事件先 `RELEASE` 后 `MISS`，见 M2 文档 §6.3）；
4. **保护关键任务**：`HIGH` 任务的预算与周期**不压缩**、不被准入拒绝，优先满足其截止时间；`MID` 同样不被压缩或拒绝。

**恢复**：当连续 `recover_windows`（默认 K=3）个窗口**同时**满足 `U < recover_th`（默认 0.8）且 `miss_rate < recover_miss_th`（默认 0.02，**可配置参数 `recover_miss_th_pm = 20`‰**）时进入恢复态（任一条件不满足则连续窗口计数清零），按 priority 升序每窗口一步回补预算/周期（`ceil` 取整与至少 +1/-1 规则见 §6 与 M2 文档 §5.2），封顶/封底到初始值；恢复态清除抑制标记 `suppressed`；回补到初始值且低载条件持续时清除该任务恢复态（带滞回，避免抖动）。

**闭环关系**（这是 ADS 的"自适应"核心）：

```
         ┌────────────────────────── 过载反馈调节 ──────────────────────────┐
         ▼                                                                  │
   任务释放 ──► 截止时间排序 ──► 预算分配 ──► 分片许可 ──► 执行分片 ──► 统计/日志
   (release)    (EDF heap)      (budget)     (admission)   (run)      (stats)
         ▲                                                                  │
         └──────────────── 准入拒绝 / 周期调整 ◄── 过载判定 ◄─────────────────┘
```

> 五环节不是并列的四个函数，而是 **相互依赖的闭环**：释放提供输入，排序决定候选，预算限制单个作业，许可决定每片放行，反馈回写预算与准入。缺任一环，ADS 就退化为普通 EDF 或普通优先级调度。

---

## 4. 调度主循环伪代码

> 说明：本段为**算法示意伪代码**（并非最终 C 接口）：`osal_time_now_ms`/`osal_sleep_ms` 仅用于表达时间推进，实际调度核心不调用 OSAL、不创建线程（由真实执行层/仿真器驱动，见 M2 文档 §4.3）；`ads_run_slice` 由驱动层实现。分片让出/逻辑抢占仅仿真路径产生 `PREEMPT`；真实执行层整函数执行，永不产生 `PREEMPT`（M2 文档 §5.6）。

```c
void ads_schedule_loop(sched_ctx_t *s, uint32_t quantum_ms) {
    while (s->running) {
        uint32_t now = osal_time_now_ms();

        /* 环节一：释放到期的周期作业 */
        ads_release_due_jobs(s, now);

        /* 环节五：周期性过载反馈 */
        if (now - s->last_feedback >= s->feedback_window_ms) {
            load_stats_t st = ads_collect_stats(s);
            if (ads_is_overloaded(&st)) ads_apply_feedback(s, &st);  /* 改预算/周期/准入 */
            else                        ads_relax_feedback(s, &st);  /* 滞回恢复 */
            s->last_feedback = now;
        }

        /* 环节二：取 EDF 次序的最优候选 */
        job_t *c = ads_heap_peek(s);
        ads_drop_expired(s, now);                 /* 硬任务过期→MISS 丢弃 */

        /* 环节四：分片许可 */
        if (c && ads_admit(s, c, now)) {
            uint32_t slice = ads_slice_len(s, c, now, quantum_ms);
            ads_run_slice(s, c, slice);           /* 环节三：执行并扣预算 */
            if (c->executed_ms >= c->budget_ms)
                ads_mark_overrun(s, c);
        } else {
            osal_sleep_ms(1);                     /* 空闲或全部被抑制 */
        }
    }
}
```

---

## 5. 与 FIFO / 固定优先级 / EDF 的对比

| 维度 | FIFO | 固定优先级（FP/RM） | EDF | **ADS** |
| --- | --- | --- | --- | --- |
| 排序依据 | 到达顺序 | 静态优先级 | 动态绝对截止时间 | 绝对截止时间 + 关键度/优先级次序 |
| 利用截止时间信息 | 否 | 间接（周期短 → 优先级高） | 是 | 是 |
| 单任务超长执行 | 拖垮后续全部 | 拖垮低优先级 | 拖垮后续（多米诺） | **预算封顶隔离** |
| 过载表现 | 雪崩 | 低优先级饿死 | 多米诺崩溃 | **自适应降级** |
| 准入控制 | 无 | 无 | 无 | **有（分片许可 + 过载拒绝）** |
| 适用场景 | 基线对照 | 经典实时 | 理论最优（未过载） | **动态/过载友好** |

**结论**：EDF 在 `U ≤ 1` 且执行时间确定时最优；ADS 用预算与反馈弥补 EDF 在过载与执行时间波动下的脆弱性，代价是少量额外调度开销（堆维护 + 统计）。

---

## 6. 过载反馈控制律（参数化）

为可复现，反馈采用确定性规则而非模糊逻辑（与 M2 文档 §5.2/§6.3 一致；百分比/千分比为整数定点，乘法用 `uint64_t` 中间量后饱和截断，核心不使用浮点）：

```
默认参数：alpha_pct=70(0.70)  beta_pct=150(1.50)  miss_th_pm=50(0.05)  recover_th_pm=800(0.80)
          recover_miss_th_pm=20(0.02，可配置)  queue_th=8  recover_windows=3  recover_step_pct=110(1.10)
上下限：  B_floor = (budget_min_ms==0) ? 1 : max(1, min(budget_min_ms, B0_i))
          P_ceil  = (period_max_ms==0)  ? UINT32_MAX : period_max_ms

每次反馈窗口（在 on_feedback 内，输入 stats 为当前窗口统计）：
  过载判定： U > 1.0 (utilization_pm>1000) 或 miss_rate > miss_th (0.05) 或 ready_q_len > queue_th
  if 过载:
      for 每个 LOW 任务（按 priority 升序）:
          B_new = max(B_floor, floor(B_i * alpha_pct / 100))     // 预算压缩
          P_new = min(P_ceil,  floor(P_i * beta_pct / 100))      // 周期放大
          if B_new > P_new: B_new = P_new
          B_i = B_new; P_i = P_new
          if utilization_pm > 1000: break                        // 不再继续压缩后续 LOW
      对全部 LOW 任务置 suppressed = true（抑制期新 LOW 作业准入拒绝）
  if miss_rate > miss_th (0.05):
      刷新类任务帧合并（丢弃中间帧）——M2 第一批不实现（帧标识/归属待确认）
  if U < recover_th (0.8) 且 miss_rate < recover_miss_th (0.02) 连续 K (3) 个窗口:
      进入恢复态（任一条件不满足则连续计数清零）；每窗口按 priority 升序一步回补：
          B_new = min(B0_i, ceil(B_i * recover_step_pct / 100))
                  若 B_i < B0_i 且结果 <= B_i：B_new = min(B0_i, B_i + 1)   // 至少 +1
          P_new = max(P0_i, ceil(P_i * 100 / recover_step_pct))
                  若 P_i > P0_i 且结果 >= P_i：P_new = max(P0_i, P_i - 1)   // 至少 -1
          if B_new > P_new: B_new = P_new
          若回补使 utilization_pm > 1000：停止本窗口后续恢复
      恢复态清除 suppressed；回补到初始值且低载条件持续时清除该任务恢复态
```

- 所有调整均保证 `Σ(B_i/P_i) ≤ 1`（压缩在利用率回到 ≤1 后停止后续 LOW，恢复使利用率超过 1 时停止本窗口后续恢复）；
- `HIGH` 关键度任务恒定不参与压缩与准入拒绝；仅 `LOW` 任务的有效预算/周期可被压缩、放大与恢复；
- `threshold`/步长等均为 `ads_params_t` 字段（默认值见 §8 与 M2 文档 §5.2），`recover_miss_th` 已定稿为可配置参数 `recover_miss_th_pm`（默认 20）；
- **`budget_min_ms`（`B_min`）与 `period_max_ms`（`P_max`）的正式默认值已由项目负责人确认为 `0`**（Q1 已确认；`0` = 不启用预算下限/周期上限约束，为正式默认语义而非临时占位；非零值按合法范围校验），不得编造其他默认数值；
- 记录每次调整到执行日志，便于实验分析"反馈生效曲线"。

---

## 7. 可调度性说明

- **充分条件（EDF，隐含截止）**：`Σ(B_i/P_i) ≤ 1` 时，单处理器上 EDF 可调度（理想执行时间假设）。
- **ADS 增强**：在 `U ≤ 1` 时行为等价于 EDF（预算未触发、无过载），性能应接近 EDF；在 `U > 1` 时，ADS 通过降级将关键任务 miss_rate 压到远低于纯 EDF，这是实验重点验证的结论。
- 实际执行时间随机，故实验用统计指标（miss_rate、响应时间分布）而非绝对可调度性判定。

---

## 8. 参数配置项（`experiments/configs/*.json`）

| 参数 | 默认 | 说明 |
| --- | --- | --- |
| `quantum_ms` | 1 | 调度分片长度（仿真分片；真实执行层整函数执行，无中途抢占、不产生 PREEMPT） |
| `feedback_window_ms` | 200 | 过载反馈周期 |
| `alpha_pct`（α） | 70（0.70） | 过载时预算压缩系数（范围 1..100） |
| `beta_pct`（β） | 150（1.50） | 过载时周期放大系数（范围 100..UINT16_MAX） |
| `miss_th_pm` | 50（0.05） | 触发反馈的 miss 率阈值（千分比，0..1000） |
| `recover_th_pm` | 800（0.80） | 触发恢复的利用率阈值（千分比，0..1000） |
| `recover_miss_th_pm` | 20（0.02） | 恢复条件 miss 率阈值（千分比，**可配置**，0..1000；本次审查定稿） |
| `queue_th` | 8 | 触发反馈的就绪队列长度阈值 |
| `recover_windows`（K） | 3 | 连续满足恢复条件的窗口数（1..255） |
| `recover_step_pct` | 110（1.10） | 恢复步长（预算 `ceil(B×1.10)`、周期 `ceil(P÷1.10)`；100..UINT16_MAX） |
| `budget_min_ms`（`B_min`） | **0（正式默认；Q1 已确认）** | LOW 压缩预算下限；`0` = 不启用预算下限约束（正式默认语义，非临时占位）；合法范围 0 或 `1..min_i(B0_i)`；非零值按合法范围校验，不得编造其他默认数值 |
| `period_max_ms`（`P_max`） | **0（正式默认；Q1 已确认）** | LOW 放大周期上限；`0` = 不启用周期上限约束（正式默认语义，非临时占位）；合法范围 0 或 `max_i(P0_i)..UINT32_MAX`；非零值按合法范围校验，不得编造其他默认数值 |

> 参数完整合法范围与 `init` 校验规则见 M2 文档 §5.2/§7.3；字段类型见 `docs/接口规范.md §4`（v0.4）。

---

## 9. 落地情况（按 M2 分批，尚未编码）

| 内容 | 状态 |
| --- | --- |
| 算法规则（五环节 + 闭环）与统计口径 | ✅ 本文档完成；统计语义定稿见 M2 文档 §5.5，PREEMPT 语义见 §5.6 |
| 数据结构（`job_t`、就绪堆、统计） | ✅ 设计完成；M2 细化见 `docs/M2_ADS技术架构设计.md §5/§7`（Q2 已确认：单实例 ≤ 2048 B、4 实例合计 ≤ 8192 B；静态断言与 `sizeof` 实测在 M2-1A） |
| 调度主循环伪代码 | ✅ 本文档完成（示意；`ads_run_slice` 由驱动层仿真器/真实执行层实现） |
| 调度接口 `include/scheduler.h` 契约与公共核心 | ⏳ **M2-1A**（接口规范 §4 v0.4 与 M2 技术架构设计 §6；含 `sched_core.c`、`sched_heap.c`、`test_scheduler.c` 基础测试、静态断言与实测、Q4 授权范围的构建配置接入） |
| FIFO / 固定优先级 / EDF 纯逻辑及测试 | ⏳ **M2-1B**（`sched_fifo.c`、`sched_fp.c`、`sched_edf.c`） |
| ADS 策略 `sched_ads.c`（反馈、LOW 压缩/恢复、抑制）及测试 | ⏳ **M2-1C**（`budget_min_ms`/`period_max_ms` 默认值已确认为 0，Q1 已确认；帧合并第一批不做） |
| 完整边界测试、M1 兼容性回归与第一批正式验收 | ⏳ **M2-1D**（含 `sizeof` 实测输出、M1 零改动核对、构建配置授权范围核对） |
| 真实执行层（作业级集中调度，不宣称中途抢占） | ⏳ M2 第二批（`runtime/sched_exec.*`，仅作 Windows 集成验证；永不产生 PREEMPT） |
| 离散事件仿真器 | ⏳ M2 第三批（见 `docs/调度实验方案.md`；作为算法对比主要依据；逻辑 PREEMPT 仅仿真路径产生） |

> **命名口径**：M1 = Runtime 基础框架（已验收）；ADS 算法、真实执行层、仿真器与对照实验统一属于 **M2**（分三批；第一批内部按 **M2-1A/1B/1C/1D** 顺序实施验收，见 M2 文档 §13）。真实执行路径受 `task_entry_t` 整函数限制，只能作业级执行；毫秒级分片/逻辑抢占（`PREEMPT`）效果由离散事件仿真验证，真实路径不宣称中途抢占且永不产生 `PREEMPT`。预算 `B_i` 等参数由 ADS 自有 `ads_task_param_t` 承载，不扩展 `task_desc_t`。Q1/Q2/Q4 已由项目负责人确认（M2 文档 v1.2 §18.2）。详见 `docs/M2_ADS技术架构设计.md`（v1.2）。

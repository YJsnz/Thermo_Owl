# Thermo_Owl M2 ADS 技术架构设计

> 文档状态：设计定稿（M2 第一批编码前确认基线：Q1/Q2/Q4 已经项目负责人确认；尚未创建任何 ADS 源文件）
> 版本：v1.2（v1.0 初次整理 → v1.1 编码前最终审查 → v1.2 项目负责人确认 Q1/Q2/Q4：参数默认值、容量口径与构建配置授权）
> 日期：2026-12-28
> 适用范围：M2（ADS 调度算法与对照实验）架构、分批开发范围、验收标准、风险与配置核对
> 关联文档：`docs/项目总体设计.md`、`docs/ADS调度算法设计.md`、`docs/调度实验方案.md`、`docs/接口规范.md`、`docs/多线程框架设计.md`、`docs/M1_Runtime开发报告.md`

本文档把 M2 阶段的技术决策固化为可执行的设计基线，**只描述设计与契约，不包含 ADS 生产代码**。本次（v1.2）只修订设计文档，不修改任何 C/H 源码、构建脚本、测试代码和实验文件，不编译、不测试；Q4 授权的构建配置修改属于 M2-1A 实施阶段事项，本次未执行。

**v1.2 编码前定稿的关键规则（各文档统一引用；Q1/Q2/Q4 已经项目负责人确认）**

| 主题 | 定稿结论 | 详见 |
|---|---|---|
| MISS / DROPPED 统计语义 | 统一统计表：正常完成、截止期超时、积压覆盖、抑制期准入拒绝、预算耗尽各自对 `miss_jobs`/`dropped_jobs`/`completed_jobs`/`overrun_jobs` 的贡献唯一确定；每个计数器对同一作业最多 +1 | §5.5 |
| 恢复机制 | `recover_miss_th_pm` 为可配置参数；连续 3 个窗口同时满足 `U<0.8` 且 `miss_rate<0.02`；LOW 预算 `ceil(1.1×)` 回补且不超过初始值；整数公式与溢出保护明确 | §5.2、§6.3 |
| PREEMPT 事件 | 仅表示**调度层逻辑抢占**；仿真路径允许产生，真实执行层永不产生；真实层不宣称可中途抢占 `task_entry` | §5.6、§6.3、§9.2、§10 |
| 事件交付机制 | 同步回调、非空 sink 每个事件恰好调用一次、禁止重入/在回调中调用调度器公共接口、sink 为空=未订阅且不补发、事件值仅在回调期间有效 | §4.3 |
| `budget_min_ms` / `period_max_ms` | **项目负责人已确认（Q1）**：正式默认值均为 `0`（不启用预算下限/周期上限约束；`0` 为正式默认语义，不再是临时占位）；非零值按合法范围校验；不得引入其他默认数值 | §5.2、§18.2 |
| 容量核算 | **项目负责人已确认（Q2）**：采用**单实例 2 KB** 限制（非全模块总量）：`sizeof(sched_impl_t) <= 2048 B`、`SCHED_MAX_INSTANCES = 4`、四实例元数据预算合计 `<= 8192 B`；其他模块静态数据/测试数据单独核算，不混入单实例大小；M2-1A 用 C11 `_Static_assert` 并 `sizeof` 实测；结构超限须报告具体字段和大小，不得绕过断言或擅自降低实例数量 | §7.1、§7.2、§18.2 |
| 构建配置授权 | **项目负责人已确认（Q4）**：M2 第一批授权修改 `CMakeLists.txt` 与必要的 Windows 构建脚本，仅限新增 ADS 源文件编译配置、新增 `test_scheduler` 测试目标、接入现有构建与测试流程、保留原有 M1 构建目标/测试目标/执行语义；禁止修改 M1 Runtime 源码与原有 M1 测试逻辑、禁止将 ADS 接入 M1 Runtime、禁止提前创建真实执行层/仿真器/JSON 解析 | §13.2、§18.2 |

---

## 0. 已确认的技术决策

| 编号 | 决策 | 说明 |
| --- | --- | --- |
| D1 | 采用方案 B | 保留 M1 Runtime，新增 ADS 共享调度核心、真实执行层和离散事件仿真器 |
| D2 | 真实执行采用作业级集中调度 | 不宣称支持函数执行中途抢占 |
| D3 | 仿真为主要依据 | 离散事件仿真作为算法性能对比的主要依据；Windows 真实执行层仅作集成验证 |
| D4 | 不扩展 `task_desc_t` | `budget_ms` 等 ADS 参数放在 ADS 自有数据结构中 |
| D5 | `SchedulerTask` 定位不变 | 保留为九个任务之一；不作为 ADS 调度核心或执行层的常驻载体；ADS 执行层独立设计 |
| D6 | `task_sched_ops_t` 保留原接口 | 仅作为可选观测接口，不承担 ADS 核心调度决策 |
| D7 | GimbalTask 依赖保持待确认 | `GimbalTask → AlgorithmTask` 继续标记为“待业务接口确认的初步依赖”，不认定为最终业务关系 |
| D8 | 第一批不做 JSON 解析器 | 第一批通过 C 内部测试配置构造任务集；JSON 加载与实验场景解析在后续批次设计 |
| D9 | 场景参数以核对为准 | S1/S3/S4 参数优先依据 `docs/ADS调度算法设计.md` 和 `docs/调度实验方案.md` 核对；未核对前不得凭空补全数值 |
| D10 | M1 边界不变 | 不修改 `task_manager.c/.h`、`task_runtime.c/.h`、`task_config.c/.h`、原有测试，不修改现有错误码与 `task_state_t` |

---

## 1. 里程碑统一口径

### 1.1 统一后的里程碑

| 阶段 | 定位与交付物 | 状态 |
| --- | --- | --- |
| 第一阶段（M0） | 项目骨架与技术设计：目录、README、设计文档、可编译骨架、OSAL Windows 初始实现 | ✅ 已完成（2026-12-28 验收） |
| **M1 Runtime 基础框架** | 第一批：任务模型与任务管理（`task.h`、`task_manager.*`）；第二批：九任务配置/注册与依赖启停编排（`task_config.*`、`task_runtime.*`）及测试 | ✅ 已完成并验收 |
| **M2 ADS 调度算法与对照实验** | 第一批（拆分子阶段）：M2-1A 调度接口 v0.4、ADS 数据结构、静态实例池、最小堆、调度核心与基础测试、容量静态断言、构建配置接入（Q4 授权范围）；M2-1B FIFO/FP/EDF 三策略及测试；M2-1C ADS 策略、过载反馈、LOW 任务压缩与恢复机制、准入抑制及测试（`budget_min_ms`/`period_max_ms` 默认值已确认为 0）；M2-1D 完整边界测试、M1 兼容性回归与正式验收；第二批：真实执行层（作业级集中调度，统计与事件输出，永不产生 PREEMPT）；第三批：离散事件仿真器（逻辑 PREEMPT）、S1–S4 配置核对/补齐、CSV/脚本/分析/实验报告 | ⏳ 进行中（设计定稿 v1.2，第一批按 M2-1A→1B→1C→1D 实施，尚未开始编码；Q1/Q2/Q4 已确认，剩余待确认项见 §18.1 Q3、Q5–Q12） |
| M3 九线程集成 | 模拟数据源接入九任务业务体、消息队列/快照/日志监控、端到端跑通 | ⏳ |
| M4 服务端 | FastAPI + SQLite + REST/WebSocket + 回放 | ⏳ |
| M5 硬件适配 | OpenHarmony OSAL 移植、接入 Hi3861 | ⏳ 待硬件 |
| M6 团队集成 | 接入清宇/王森/肖振豪模块，整机联调 | ⏳ |

### 1.2 命名规则

1. **M1** 只指 Runtime 基础框架（已验收）；其历史子批次继续称“M1 第一批”“M1 第二批”，不再把 ADS 调度器、真实执行层或仿真器称为 M1。
2. **M2** 统一指“ADS 调度算法与对照实验”，包含第一批（接口/数据结构/核心/纯逻辑测试）、第二批（真实执行层与统计）、第三批（仿真器/场景/实验分析与报告）。
3. **M3** 指九线程业务集成（含 `contracts.h`、`task_log`、消息队列、快照、监控与业务任务入口）。
4. 后续 M4–M6 编号与各文档原有规划一致，不作变更。

### 1.3 本次统一的冲突修正对照

| 文档 | 原表述 | 统一后 |
| --- | --- | --- |
| `docs/项目总体设计.md §8` | M1 含 ADS/仿真器；M2 为对照实验 | M1 = Runtime 基础框架；ADS 调度与对照实验统一归 M2（三批） |
| `docs/ADS调度算法设计.md` 开头/§9 | “具体编码在 M1 阶段实现”；`sched_ads.c`/仿真器 ⏳ M1 | ⏳ M2 第一批（M2-1A/1B/1C/1D）/第三批，详见本文档 |
| `docs/调度实验方案.md §10` | 仿真器“M1 编码”；脚本/报告 ⏳ M2 | 仿真器、脚本、报告统一 ⏳ M2 第三批 |
| `docs/接口规范.md §13` | `scheduler.h` ⏳ M1；`contracts.h` ⏳ M1 | `scheduler.h` ⏳ M2 第一批（M2-1A 接口契约、M2-1B/1C 策略、M2-1D 验收）；`contracts.h`/`task_log` ⏳ M3 |
| `docs/多线程框架设计.md §9` | “快照/日志/监控 实现 M1/M3” | 实现 M3；新增 M2 一/二/三批条目 |
| `docs/M1_Runtime开发报告.md` | 历史交付记录 | 保留历史正文，仅加“阶段命名说明” |
| `docs/第一阶段验收报告.md` | 历史验收记录 | 保留不改 |

---

## 2. M2 总体架构

### 2.1 组件关系图

```
┌──────────────────────────── M2：ADS 调度算法与对照实验 ────────────────────────────┐
│                                                                                    │
│  ┌────────────────────────────┐         ┌──────────────────────────────────────┐  │
│  │ 调度接口 include/scheduler.h │◄────────┤ 共享调度核心 firmware/ads/            │  │
│  │  sched_policy_t / ops /     │         │  ads_types.h  作业/参数/统计           │  │
│  │  ads_task_param_t /         │         │  sched_internal.h  实例/作业槽/统计     │  │
│  │  load_stats_t               │         │  ads_heap.c    最小堆                  │  │
│  └────────────────────────────┘         │  sched_core.c  公共核心/校验/统计/事件  │  │
│                                          │  sched_fifo.c / sched_fp.c            │  │
│                                          │  sched_edf.c / sched_ads.c            │  │
│                                          └───────▲──────────────────────▲────────┘  │
│                                                  │ scheduler_ops_t      │           │
│                              ┌───────────────────┴──────┐    ┌──────────┴─────────┐  │
│                              │ 真实执行层 runtime/       │    │ 离散事件仿真器      │  │
│                              │ sched_exec.*（M2 第二批） │    │ ads/sim/（第三批） │  │
│                              │ OSAL 真实时间/线程        │    │ 虚拟时钟/确定性    │  │
│                              └──────────────────────────┘    └────────────────────┘  │
│                                                                                    │
│  ┌──────────────── 保留的 M1 Runtime（不修改） ───────────────────────────────────┐  │
│  │ task_manager.* / task_config.* / task_runtime.* / include/task.h              │  │
│  │ task_sched_ops_t：可选观测接口（不承担核心调度决策，默认不启用）                 │  │
│  └───────────────────────────────────────────────────────────────────────────────┘  │
└────────────────────────────────────────────────────────────────────────────────────┘
```

### 2.2 组件职责

| 组件 | 目录/文件（规划） | 批次 | 职责 | 禁止事项 |
| --- | --- | --- | --- | --- |
| 调度接口 | `firmware/include/scheduler.h` | 第一批 | 公开契约：策略枚举、ADS 任务参数/反馈参数、统计结构、`scheduler_ops_t`、工厂与查询接口 | 不包含 `job_t` 等内部结构；不含平台 API |
| 共享调度核心 | `firmware/ads/*` | 第一批（纯逻辑） | 作业释放/排序/预算/准入/过期/完成/统计/反馈；四种策略；与驱动层无关的纯逻辑 | 不 include `osal.h`、不 include `runtime/`、不创建线程、不 sleep、不动态分配 |
| 真实执行层 | `firmware/runtime/sched_exec.*` | 第二批 | 用 OSAL 真实时间驱动调度核心，作业级集中执行任务入口，生成事件/统计 | 不修改 M1 文件；不宣称任务函数中途抢占；不承载调度决策算法 |
| 离散事件仿真器 | `firmware/ads/sim/*` | 第三批 | 虚拟时钟事件驱动，复用同一调度核心，输出每作业记录 CSV 与汇总 | 不依赖墙钟；不调用 OSAL；不使用真实线程 |
| M1 Runtime | `firmware/runtime/task_manager.*` 等 | M1（只读） | 任务注册/启动/停止/状态、九任务配置、依赖启停编排 | M2 期间不修改；`task_sched_ops_t` 保持原接口 |
| 配置与实验产物 | `experiments/`、`scripts/` | 第三批 | S1–S4 配置（核对后）、仿真结果 CSV、批量脚本、分析脚本与报告 | S1–S4 参数未核对前不得补全；结果不得手工篡改 |

### 2.3 依赖规则

```
ads 核心（firmware/ads/*.c） ──► include/scheduler.h、include/task.h、include/thermo_owl.h
        ▲
        ├── runtime/sched_exec.*（M2 第二批，另依赖 include/osal.h）
        └── ads/sim/*（M2 第三批，仅依赖核心与标准 C 库）

M1 runtime 既有文件（task_manager/task_config/task_runtime）──► 不依赖 ads/，保持不变
```

- `ads/` 调度核心不得出现 `<windows.h>`、`pthread.h`、OSAL 头文件或 `runtime/` 业务头文件。
- 只有 `firmware/runtime/sched_exec.*` 可以同时依赖 `ads/` 与 `osal.h`；它属于 M2 新增文件，不属于 M1 既有文件。
- `app/` 不直接调用平台 API；M2 不新增业务任务；OpenHarmony 迁移时只替换 OSAL 实现（M5）。

### 2.4 三条运行路径

1. **M1 基础线程路径（保留、不修改）**：`task_manager` 为每个任务创建独立 OS 线程，任务按周期 sleep 执行；不注册 `task_sched_ops_t` 时行为完全不变。该路径不是 ADS 的真实调度承载路径。
2. **M2 真实执行层路径（第二批）**：`sched_exec` 以单执行线程/事件循环按 `scheduler_ops_t` 做作业级集中调度：释放 → `pick_next` → 调用一次完整 `entry(arg)` → 记账/完成 → 下一作业。用于 Windows 真实时间集成验证，**不宣称函数执行中途抢占**，不作为算法性能对比依据。
3. **M2 离散事件仿真路径（第三批）**：单线程虚拟时钟事件驱动，任务不真正 sleep，按配置模型产生释放与执行量，复用同一调度核心；确定性、可复现，是 FIFO/FP/EDF/ADS 对比实验的**主要依据**。

---

## 3. Runtime 与 ADS 职责边界

| 职责 | 承担者 | 边界说明 |
| --- | --- | --- |
| 任务元数据与九任务静态配置 | M1 `task_config.*` / `task.h` | M2 只读取（或测试中独立构造），不扩展 `task_desc_t` |
| 任务生命周期（注册/启动/停止/状态） | M1 `task_manager.*` / `task_runtime.*` | M2 不修改；真实执行层不替换该生命周期管理 |
| 周期唤醒/线程调度 | M1 各任务线程（保留） | 不属于 ADS 核心；ADS 核心不创建线程 |
| 作业释放、就绪排序、分片许可、预算/截止判定 | **ADS 调度核心** | 真实执行层与仿真器只驱动核心，不各写一套决策逻辑 |
| 过载反馈与自适应调整 | **ADS 调度核心（`sched_ads.c`）** | 调整 ADS 自有有效参数；HIGH 关键度不压缩；不改 M1 数据 |
| 任务函数实际执行 | 真实执行层调用 `entry`；仿真器用执行时间模型 | 真实路径作业级；仿真路径虚拟分片 |
| 调度事件/统计输出 | 核心计数与事件 sink；驱动层负责汇总/落盘 | 核心不写文件、不打印日志 |
| 可选观测/准入钩子 | M1 `task_sched_ops_t`（可选） | 保留原接口，仅观测/限流；**不承担核心调度决策**；默认不启用 |
| `SchedulerTask` | 九个任务之一 | 保留为普通配置任务；**不是** ADS 核心或执行层载体；业务职责待 M3/业务确认 |
| 对照实验与报告 | 第三批仿真器 + 脚本 + 分析 | 以仿真数据为准 |

**边界约束**

- M1 文件零改动；不向 `task_state_t` 增加枚举值；不新增错误码；`task_desc_t`、`task_sched_ops_t` 签名保持不变。
- ADS 作业状态（READY/RUNNING/DONE/DROPPED/OVERRUN）为 ADS 私有 `job_state_t`，与 M1 `task_state_t` 无关。
- 若后续启用 `task_sched_ops_t` 观测适配，它只作为附加观测/限流层，不得成为 ADS 核心决策的依赖；其并发与 ID 映射风险见 §12（R3、R4）。

---

## 4. `scheduler_ops_t` 的接口定位

### 4.1 定位

- `scheduler_ops_t` 是 ADS 调度核心对驱动层（真实执行层 / 离散事件仿真器）暴露的**唯一算法扩展契约**。驱动层负责时间推进、作业释放、执行/推进、结果采集；调度核心只负责排序、预算、截止期、准入与过载反馈决策。
- 它**不负责**：创建线程、sleep、调用 OSAL、执行任务函数、写文件/打印日志、管理 M1 任务状态。
- 四种策略导出同一张操作表；参数校验、作业槽、最小堆、统计、事件等公共逻辑由核心公共实现，策略只决定排序键及 ADS 的准入/反馈行为。

### 4.2 与 `task_sched_ops_t` 的关系

| 维度 | `scheduler_ops_t`（M2，ADS 核心契约） | `task_sched_ops_t`（M1，保留原接口） |
| --- | --- | --- |
| 所属层 | `include/scheduler.h` + `firmware/ads/` | `firmware/runtime/task_manager.h`（**不修改**） |
| 调用位置 | 驱动层（真实执行层 / 仿真器）单线程串行调用 | 各任务自己的 OS 线程内由 `task_trampoline` 调用 |
| 调用时机/参数 | 释放、选择、分片记账、作业完成、反馈窗口，显式传入 `now_ms` 与 `ads_task_param_t` | 周期任务每轮执行前 `on_task_ready(task_id, ctx)`、执行后 `on_task_done(task_id, exec_ms, ctx)` |
| 能做什么 | 完整调度决策：排序、预算、截止、准入、反馈、统计 | 仅对当前任务本次周期放行/拒绝，接收耗时；无队列、无法指定顺序/时长/抢占 |
| 并发特性 | 核心非线程安全，由驱动层保证单线程串行 | 多任务线程可并发进入回调，且位于锁外；需静态 `ops` 与启动前绑定 |
| M2 定位 | **唯一核心调度路径** | **可选观测/限流接口**，默认不启用，不承担核心决策 |

### 4.3 调用约定与线程模型

1. **串行调用**：同一 `scheduler_t` 实例的所有操作必须由单一驱动线程串行执行（真实执行层采用单执行线程；仿真器天然单线程）。核心内部不加锁，不保证并发安全。
2. **一次作业的调用顺序**：

```
on_release(task_id, release_ms)        /* 释放：生成作业、入堆；积压时丢弃旧作业 */
pick_next(now_ms)                      /* 返回 task_id 或 -1；内部清理过期/耗尽作业 */
（驱动层执行：真实执行层调用一次 entry；仿真器按事件推进虚拟时间）
on_slice_end(task_id, slice_ms, now_ms) /* 1..n 次分片记账；累计达到预算则标记 OVERRUN 并出堆 */
若作业执行完毕：on_job_complete(task_id, now_ms)  /* -> DONE */
每个 feedback_window_ms 边界：
  scheduler_collect_stats(s, now_ms, &stats);  on_feedback(s, &stats);
```

   - 真实执行层一次 `entry` 运行结束后，若耗时小于剩余预算，可一次 `on_slice_end(used)` + `on_job_complete`；若超过预算，`on_slice_end` 内先标记 OVERRUN，后续 `on_job_complete` 不覆盖终态。
   - 仿真器按 `quantum_ms` 分段调用 `on_slice_end`，累计执行量达到本次作业工作量时调用 `on_job_complete`。
3. **反馈窗口边界**：由驱动层维护 `last_feedback_ms`；当 `now_ms - last_feedback_ms >= feedback_window_ms` 时调用 `scheduler_collect_stats` 与 `on_feedback`。所有策略的 `on_feedback` 都必须实现，至少完成公共的窗口统计重置；`on_feedback` 返回后窗口计数清零，`window_ms` 起始时刻更新为 `stats->now_ms`。
4. **事件交付契约（同步回调，可实现的“不丢失”定义）**：
   - **同步交付**：事件在核心完成对应状态迁移的调用栈内、于事件发生点立即调用 sink；核心**没有**内部事件队列、后台线程、延迟派发或补发机制。核心调用返回时，该调用内产生的事件已全部交付完毕。
   - **sink 为空 = 未订阅**：`sink == NULL` 时不构造事件、不调用回调（不算丢失）；`scheduler_set_event_sink(s, NULL, NULL)` 仅取消订阅并返回 `OWL_OK`；重新设置 sink 后**不补发**未订阅期间的事件。核心统计与状态机不依赖 sink 是否存在。
   - **不丢事件的实现含义**：只要 sink 非 NULL，每个产生的事件核心**恰好同步调用 sink 一次**（调用次数等于事件发生次数，不合并、不丢弃、不重试、无溢出队列）；sink 返回类型为 `void`，核心不感知回调内部结果。需要异步、落盘或跨线程处理时，使用方必须在 sink 内**把事件结构体按值拷贝**到自有缓冲并自行处理容量与溢出；核心只保证“同步调用恰好一次”。
   - **事件对象生命周期**：传入 sink 的 `const exec_log_t *ev` 指向核心调用栈上的临时结构体，仅在本次回调期间有效；回调不得保存该指针（需要留存须拷贝结构体值）。
   - **禁止重入与禁止回调内调用调度器接口**：回调执行期间**不得**调用任何调度器公共接口（`scheduler_create/destroy/get_ops/collect_stats/get_effective_param/set_event_sink`）或任何 `scheduler_ops_t` 回调（包括修改 sink 本身）。违反属调用方错误，核心不做递归保护，行为未定义。
   - **回调内允许的操作**：读取事件值与 `user` 上下文、写入调用方自有缓冲区/计数器、执行短小无阻塞计算；不得阻塞、睡眠、做文件/控制台 I/O 或动态分配。
   - **事件产生与交付顺序**（同一核心调用内按此顺序同步交付）：
     - `on_release`：先对新作业发 `RELEASE`；随后若有同任务旧作业被积压覆盖，对**旧作业**发 `MISS`；若新作业被准入拒绝，对新作业发 `MISS`（即该作业先 `RELEASE` 后 `MISS`）。
     - `pick_next`：先对过期清理的作业按清理顺序发 `MISS`；再在发生逻辑切换时对被换下的仍为 `RUNNING` 的作业发 `PREEMPT`；最后对新选中的作业发 `START`（仅切换时）。
     - `on_slice_end`：作业累计执行达到预算转 `OVERRUN` 时发 `OVERRUN`（不另发 `MISS`／`COMPLETE`）。
     - `on_job_complete`：作业转 `DONE` 时发 `COMPLETE`。
     - `scheduler_collect_stats`、`scheduler_get_effective_param`、`scheduler_set_event_sink`、`scheduler_destroy`、`scheduler_get_ops` 不产生事件。
   - **事件集合（第一批全部支持）**：`RELEASE` / `START` / `PREEMPT` / `COMPLETE` / `MISS` / `OVERRUN`（复用 `task.h` 的 `log_event_t`）。`PREEMPT` 语义见 §5.6：第一批由核心实现（`pick_next` 逻辑切换时产生），仿真路径允许产生，真实执行层永不产生。
   - **事件关联作业的说明**：`exec_log_t` 不扩展、不含 `job_id`；同一任务的锁存事件通过 `deadline_ms`（绝对截止）与调用上下文关联到具体作业，驱动层在 sink 内自行维护 `job_id` 映射（例如依据 RELEASE/COMPLETE 事件与 `pick_next` 返回值）。
5. **错误与健壮性**：对未在 `init` 参数表中的 `task_id` 或不在合法状态的调用，核心安全忽略（不崩溃、不改统计）；非法参数在 `init` 阶段返回 `OWL_ERR_PARAM`。

### 4.4 契约细化说明（相对 `docs/接口规范.md` v0.1 §4 草案）

以下细化发生在 `include/scheduler.h` 尚未创建之前，不涉及任何已实现代码，也不修改 M1：

1. `init` 改为接收 `const ads_task_param_t *tasks, int n, const ads_params_t *cfg`：`task_desc_t` 无 `budget_ms`，决策 4 明确不扩展 `task_desc_t`，故 ADS 自有参数结构承载预算等字段。
2. 新增 `on_job_complete`：原 `on_slice_end` 无法区分“分片让出（作业未完成）”与“作业完成”，无法让核心正确维护 DONE / OVERRUN / 统计。
3. 补充 `load_stats_t` 具体字段定义；`on_slice_end` 的 `executed_ms` 明确为**本次分片增量**。
4. 新增公共接口 `scheduler_collect_stats`、`scheduler_get_effective_param`、`scheduler_set_event_sink`：供驱动层获取反馈窗口统计、查询反馈调整后的有效参数（周期/预算）、接收调度事件。
5. 接口规范 §4 已同步为 v0.4（M2 第一批编码前负责人确认版：Q1/Q2/Q4 已确认，统计语义、恢复公式、PREEMPT、事件交付契约、参数默认值与合法范围、单实例容量口径与构建配置授权），版本变更记录见接口规范 §12。

---

## 5. 作业与参数数据结构

### 5.1 `ads_task_param_t`（公共，定义于 `include/scheduler.h`）

| 字段 | 类型 | 来源与说明 |
| --- | --- | --- |
| `task_id` | `uint16_t` | 统一 `task_id_t`（1..`TASK_ID_COUNT`）；**不使用**任务管理器内部自增 ID |
| `period_ms` | `uint32_t` | 任务周期，必须 > 0（M2 仅周期任务进入 ADS，一次性/事件任务暂不纳入） |
| `deadline_ms` | `uint32_t` | 相对截止，必须满足 `1 <= deadline_ms <= period_ms`（现有九任务均 `D = P`） |
| `budget_ms` | `uint32_t` | 每周期执行预算，必须满足 `1 <= budget_ms <= period_ms`；来自 ADS 配置（后续由任务集 JSON 映射），不来自 `task_desc_t` |
| `priority` | `int` | 0..31，越大越高；来自 `task_desc_t.priority` |
| `criticality` | `criticality_t` | `CRIT_LOW/CRIT_MID/CRIT_HIGH`；来自 `task_desc_t.criticality` |

`init` 校验规则：`n` 范围 `1..SCHED_MAX_TASKS`；`tasks` 非 NULL；各字段满足上表范围；`task_id` 不重复；否则返回 `OWL_ERR_PARAM`。`cfg` 为 NULL 时使用默认参数（下表）；`cfg` 非 NULL 时 `quantum_ms == 0` 或 `feedback_window_ms == 0` 返回 `OWL_ERR_PARAM`，其余字段按其值生效。

### 5.2 `ads_params_t`（公共，定义于 `include/scheduler.h`）

| 字段 | 默认值 | 合法范围（`init` 校验） | 说明 |
| --- | --- | --- | --- |
| `quantum_ms` | 1 | `>= 1`（建议上限 1000） | 仿真分片长度；真实执行层不使用分片抢占 |
| `feedback_window_ms` | 200 | `>= 1` | 反馈窗口 |
| `alpha_pct` | 70（0.70） | `1..100` | 过载时 LOW 任务预算压缩系数（不得放大预算） |
| `beta_pct` | 150（1.50） | `100..UINT16_MAX` | 过载时 LOW 任务周期放大系数（不得缩短周期） |
| `miss_th_pm` | 50（0.05） | `0..1000` | 触发反馈的 miss 率阈值（千分比） |
| `recover_th_pm` | 800（0.80） | `0..1000` | 触发恢复的利用率阈值（千分比） |
| `recover_miss_th_pm` | 20（0.02） | `0..1000` | **可配置参数（本次审查定稿）**：恢复条件中的 miss 率阈值（千分比） |
| `queue_th` | 8 | `0..UINT16_MAX` | 触发反馈的就绪队列长度阈值 |
| `recover_windows` | 3 | `1..255`（字段为 `uint8_t`） | 连续满足恢复条件的窗口数 |
| `recover_step_pct` | 110（1.10） | `100..UINT16_MAX` | 恢复步长（百分数） |
| `budget_min_ms` | **0（正式默认；Q1 已确认）** | `0`，或 `1..min_i(初始 budget_ms_i)` | `0` = 不启用预算下限约束（压缩后至少 1 ms），为正式默认语义而非临时占位；非零值按合法范围校验；不得引入其他默认数值 |
| `period_max_ms` | **0（正式默认；Q1 已确认）** | `0`，或 `max_i(初始 period_ms_i)..UINT32_MAX` | `0` = 不启用周期上限约束，为正式默认语义而非临时占位；非零值按合法范围校验；不得引入其他默认数值 |

- **Q1 已确认（项目负责人，2026-12-28）**：`budget_min_ms` 与 `period_max_ms` 的正式默认值均为 `0`，表示默认不启用预算下限与周期上限约束；`0` 是正式默认语义，不再作为临时占位值。`cfg == NULL` 时使用本表默认参数（含 `budget_min_ms = 0`、`period_max_ms = 0`）。非零值按合法范围在 `init` 校验：若 `budget_min_ms > 0` 且大于任一任务的初始预算，或 `period_max_ms > 0` 且小于任一任务的初始周期，返回 `OWL_ERR_PARAM`。不得擅自引入其他默认数值；依据见 §18.2。
- 所有比例采用整数定点（百分数 `*_pct`、千分比 `*_pm`），核心不使用浮点，适配无 FPU 的 Hi3861。
- **压缩（仅过载窗口内对 `CRIT_LOW` 任务）**，记当前有效值 `B_i`/`P_i`、初始值 `B0_i`/`P0_i`：
  - 预算：`B_floor = (budget_min_ms == 0) ? 1 : max(1, min(budget_min_ms, B0_i))`；`B_new = max(B_floor, floor(B_i * alpha_pct / 100))`，结果至少 1 ms。
  - 周期：`P_ceil = (period_max_ms == 0) ? UINT32_MAX : period_max_ms`；`P_new = min(P_ceil, floor(P_i * beta_pct / 100))`，且不得小于当前 `P_i`（计算结果 < `P_i` 时保持不变）。
  - 约束：调整后若 `B_new > P_new`，令 `B_new = P_new`；若 `utilization_pm > 1000`（`Σ floor(B_k*1000/P_k) > 1000`），停止本窗口后续压缩动作，保持已生效的调整。
- **恢复（仅对处于压缩状态的 `CRIT_LOW` 任务）**：
  - 触发条件：**连续** `recover_windows`（默认 3）个反馈窗口**同时**满足 `utilization_pm < recover_th_pm`（默认 800）且 `miss_rate_pm < recover_miss_th_pm`（默认 20，可配置）；任一窗口不满足则连续计数清零（不是累计计数）。
  - 达到连续窗口数后，每个后续恢复窗口对 LOW 任务按 `priority` 升序执行一步回补（每任务每窗口最多一步）：
    - 预算：`B_new = min(B0_i, ceil(B_i * recover_step_pct / 100))`，`ceil` 按整数实现 `(B_i * recover_step_pct + 99) / 100`；若 `B_i < B0_i` 且结果 `<= B_i`，则取 `B_new = min(B0_i, B_i + 1)`（保证严格回补）；不超过初始预算 `B0_i`。
    - 周期：`P_new = max(P0_i, ceil(P_i * 100 / recover_step_pct))`，`ceil` 按整数实现 `(P_i * 100 + recover_step_pct - 1) / recover_step_pct`；若 `P_i > P0_i` 且结果 `>= P_i`，则取 `P_new = max(P0_i, P_i - 1)`（保证严格回落）；不低于初始周期 `P0_i`。
    - 约束：若 `B_new > P_new` 则令 `B_new = P_new`；若本步使 `utilization_pm > 1000`，本窗口停止该任务及后续任务的恢复（保持上一步之前的值，不产生 `U>1` 的有效参数）。
- **整数运算与溢出保护（强制）**：
  1. 所有比例乘法（`B * *_pct`、`P * *_pct`、`P * 100` 等）必须先提升到 `uint64_t` 计算，再比较、取整并截断回目标字段类型；禁止在 `uint32_t`/`uint16_t` 上直接相乘（例如 `UINT32_MAX * 110` 会溢出 32 位）。
  2. 超过目标字段可表示范围时饱和截断（`UINT32_MAX` 或字段上限），不得回绕为 0；`B` 下限为 1，`P` 下限为 `B`（压缩）或 `P0_i`（恢复）。
  3. `job_t.deadline_ms = release_ms + deadline_ms` 使用 `uint64_t` 计算后饱和截断到 `UINT32_MAX`；仿真虚拟时钟使用 `uint64_t`，不存在该截断问题。
  4. `budget_left = (executed_ms >= budget_ms) ? 0 : (budget_ms - executed_ms)` 防无符号下溢；时间差统一用无符号差值计算（`now - start`），禁止有符号减法溢出。
  5. `utilization_pm` 采用 `Σ floor(B_k * 1000 / P_k)`（`uint64_t` 累加后截断/比较），`Σ(B/P) <= 1` 以 `utilization_pm <= 1000` 判定。
- **过载判定**：`utilization_pm > 1000` 或 `miss_rate_pm > miss_th_pm` 或 `ready_q_len > queue_th`；**恢复判定**：连续 `recover_windows` 个窗口同时满足 `utilization_pm < recover_th_pm` 且 `miss_rate_pm < recover_miss_th_pm`（数值来自 ADS 设计 §6/§8，`recover_miss_th_pm` 为可配置参数）。

### 5.3 `job_t` 与 `job_state_t`（ADS 私有，规划 `firmware/ads/ads_types.h`）

```c
typedef enum {
    JOB_STATE_FREE = 0,      /* 空闲作业槽 */
    JOB_STATE_READY,         /* 已释放，等待调度 */
    JOB_STATE_RUNNING,       /* 已被 pick_next 选中开始执行 */
    JOB_STATE_DONE,          /* 执行完成 */
    JOB_STATE_DROPPED,       /* 丢弃：积压覆盖 / 过期 MISS / 准入拒绝 */
    JOB_STATE_OVERRUN        /* 预算耗尽仍未完成 */
} job_state_t;

typedef struct {
    uint32_t      job_id;        /* 核心自增编号（>=1），用于日志/实验关联 */
    uint16_t      task_id;       /* 统一 task_id_t */
    int           priority;      /* 继承任务参数（反馈不修改优先级） */
    criticality_t criticality;   /* 继承任务参数 */
    uint32_t      release_ms;
    uint32_t      deadline_ms;   /* 绝对截止 = release_ms + D_i */
    uint32_t      budget_ms;     /* 本作业有效预算（释放时取有效参数） */
    uint32_t      executed_ms;   /* 已执行累计（on_slice_end 累加） */
    job_state_t   state;
} job_t;
```

- 每个任务最多保留 1 个未完成作业槽（积压上限 1）：新作业释放时若旧作业仍为 READY/RUNNING，则旧作业标记 `DROPPED` 并计入 miss/dropped，新作业入堆（对应 ADS 设计 §3.1“丢弃最旧并记 miss”）。
- 作业终态为 `DONE` / `DROPPED` / `OVERRUN`，终态互斥且不被后续 `on_job_complete` 覆盖。
- `job_state_t` 为 ADS 私有枚举，**不扩展** M1 `task_state_t`。
- 剩余预算 `budget_left = (executed_ms >= budget_ms) ? 0 : (budget_ms - executed_ms)`（对应 `exec_log_t.budget_left`）。

### 5.4 `load_stats_t`（公共，定义于 `include/scheduler.h`）

| 字段 | 口径 |
| --- | --- |
| `now_ms` / `window_ms` | 本次统计时刻与反馈窗口长度 |
| `utilization_pm` | 按当前有效参数表计算 `Σ(B_i * 1000 / P_i)`，如 850 = 0.85 |
| `total_jobs` / `completed_jobs` / `miss_jobs` / `overrun_jobs` / `dropped_jobs` | **当前反馈窗口内**计数；严格按 §5.5 统计表计算（每作业每计数器最多 +1） |
| `miss_rate_pm` / `overrun_rate_pm` | 当前窗口内 `floor(miss_jobs * 1000 / total_jobs)`、`floor(overrun_jobs * 1000 / total_jobs)`（`total_jobs==0` 时为 0；`uint64_t` 计算防溢出） |
| `ready_q_len` | 调用时刻就绪堆中的作业数 |
| `avg_ready_q_x100` | 当前窗口内采样平均就绪队列长度 ×100（定点） |
| `context_switches` | 自 `init` 起累计的作业切换次数（`pick_next` 返回的有效 `task_id` 与上次选中不同即 +1；返回 -1 不计） |

- 窗口字段在每次 `on_feedback` 返回后清零；累计统计（如总作业数、总切换数）由驱动层根据事件 sink 或自行累计，不依赖核心长期字段。
- `total_jobs` 在释放所在窗口计数，`completed/miss/overrun/dropped` 在终态发生所在窗口计数；跨窗口时同一作业的 `total_jobs` 与终态计数可能落在不同反馈窗口（全局汇总口径仍一致）。

### 5.5 作业统计语义（MISS / DROPPED / OVERRUN）——审查定稿

> 本节是各文档与实现唯一的统计口径来源。**核心：每个作业在释放时 `total_jobs +1`；同一作业的每个计数器最多 +1；进入终态后重复回调不得再改任何计数。**

| 情形 | 作业终态 | `miss_jobs` | `dropped_jobs` | `completed_jobs` | `overrun_jobs` | 事件序列 | 说明 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 正常完成（`on_job_complete` 对 READY/RUNNING 作业调用且作业未过期） | `DONE` | 0 | 0 | **+1** | 0 | `COMPLETE` | 唯一增加 `completed_jobs` 的情形 |
| 截止期超时（`pick_next` 清理 `now >= deadline` 且未达终态的作业） | `DROPPED` | **+1** | **+1** | 0 | 0 | `MISS` | 过期清理每个作业只执行一次 |
| 积压上限覆盖（`on_release` 时同任务旧作业仍为 READY/RUNNING） | 旧作业 `DROPPED` | **+1** | **+1** | 0 | 0 | 先 `RELEASE`（新作业），再 `MISS`（旧作业） | 旧作业不会再次被计数；新作业继续入堆或被拒绝 |
| 抑制期准入拒绝（ADS `suppressed` 下新释放的 `CRIT_LOW` 作业） | 新作业 `DROPPED` | **+1** | **+1** | 0 | 0 | `RELEASE` 后 `MISS`（同一作业） | `total_jobs` 已在释放时 +1；`HIGH` 不受抑制 |
| 预算耗尽（`on_slice_end` 累计执行 `>=` 预算且作业未完成） | `OVERRUN` | **+1** | 0 | 0 | **+1** | `OVERRUN` | 本周期不再调度；不视为“丢弃”，`dropped_jobs` 不变 |
| 非法调用（未知 `task_id`、未初始化、终态作业重复回调） | 无变化 | 0 | 0 | 0 | 0 | 无 | 安全忽略，不改统计 |

- **字段语义**：
  - `miss_jobs` = 窗口内未按时完成（截止期错失）的作业数；按定稿口径包含预算耗尽（`OVERRUN`），即 **`miss_jobs = completed 之外的终态作业计数` 在全局汇总下**；窗口边界处各计数器独立累计。
  - `dropped_jobs` = 窗口内因核心丢弃规则（截止期超时、积压覆盖、抑制期准入拒绝）转 `DROPPED` 的作业总数；不含 `OVERRUN`。
  - **`dropped_jobs` 是 `miss_jobs` 的子集；`overrun_jobs` 也是 `miss_jobs` 的子集**（两者互斥：作业终态只能是 DROPPED 或 OVERRUN 之一）；`completed_jobs` 与 `miss_jobs` 互斥。
  - `overrun_jobs` = 预算耗尽转 `OVERRUN` 的作业数；按 ADS §3.3，软实时任务剩余工作顺延下一周期，在全局汇总中**同时计为 miss（`missed=1, overrun=1`）**，防止通过压低预算把 miss 转为不计入 miss 的 overrun 而美化 miss 率（实验方案 CSV 的 `missed`、`overrun` 两列含义与此一致）。
- **不重复计数规则**：同一作业进入终态后即从就绪/运行集合移除，核心对该终态的 `pick_next`/`on_slice_end`/`on_job_complete`/`on_release` 覆盖路径不再累加任何计数器；积压覆盖只对旧作业加一次；准入拒绝只对新作业加一次；过期清理只对未终态作业加一次。
- 后续若实现“刷新型任务帧合并/丢弃中间帧”，其被合并丢弃的帧如何计入 `dropped_jobs`/`miss_jobs` 另行评审并补入本表；**M2 第一批不实现帧合并，不产生该类计数**。

### 5.6 事件复用（`task.h` 的 `exec_log_t` / `log_event_t`）与 PREEMPT 语义

- 核心事件通过 `sched_event_sink_t(user, const exec_log_t*)` 上报，不新增公共事件结构、不修改 `task.h`；交付机制（同步回调、恰好一次、禁止重入、sink 为空处理等）见 §4.3。
- 字段填充约定：`time_ms` = 事件发生时刻；`task_id` = 统一 `task_id_t`；`event` = `LOG_EVT_RELEASE/START/PREEMPT/COMPLETE/MISS/OVERRUN`；`exec_ms` = 事件时刻作业累计 `executed_ms`。在正常驱动顺序（先 `pick_next` 后 `on_slice_end`）下，RELEASE 与首次 START 的 `exec_ms=0`；PREEMPT 为被换下作业的累计值。Q-10 方案 B 越序边界特例：若 READY 作业在首次 START 前已先调用 `on_slice_end` 并累计了 `executed_ms`（例如累计 5 ms），则其首次 START 的 `exec_ms` 为该当前累计 `executed_ms`，不强制为 0；该特例不改变正常驱动顺序下首次 START 的 `exec_ms=0` 语义。`deadline_ms` = 作业绝对截止；`budget_left` = 作业当前剩余预算。
- **第一批必须支持全部六类事件**：`RELEASE`、`START`、`PREEMPT`、`COMPLETE`、`MISS`、`OVERRUN`；事件顺序见 §4.3。
- **`PREEMPT` 精确语义（仅逻辑抢占）**：
  - 定义：`pick_next(s, now)` 选中的有效 `task_id`（≠ -1）与 `last_running_task` 不同，且 `last_running_task` 对应的作业当前仍为 `RUNNING`（未达 `DONE/DROPPED/OVERRUN` 终态）时，对被换下的作业发 `PREEMPT`。
  - 若上次选中的作业已终态（正常完成、过期、预算耗尽等），换到新作业时**不发** `PREEMPT`（只按规则计 `context_switches` 并对新作业发 `START`）；`pick_next` 返回 -1 时不改 `last_running_task`、不发事件、不计切换。
  - **允许产生 PREEMPT 的路径**：核心逻辑（第一批实现，M2-1B/M2-1C 测试验证）；离散事件仿真路径（分片到期后重新 `pick_next` 选中其他作业，属**逻辑抢占/分片让出重调度**，M2 第三批验收）。
  - **禁止宣称/不会产生 PREEMPT 的路径**：M2 真实执行层（`sched_exec`）因 `task_entry_t` 整函数调用不可中途打断，每次 `entry` 返回后即调用 `on_slice_end` + `on_job_complete`，不留下 `RUNNING` 未完成作业，**永不产生 `PREEMPT`**；任何文档、日志、报告不得将真实执行层的作业间切换描述为“函数执行中途抢占”。真实层的作业间切换只体现为 `START`/`context_switches`。

---

## 6. `scheduler.h` 接口契约（第一批评审基线）

> 完整 C 声明见 `docs/接口规范.md §4`（v0.4）。本节给出逐函数语义、校验规则与错误约定，作为 M2 第一批（M2-1A 接口契约）实现的验收基线。`include/scheduler.h` 尚未创建。

### 6.1 导出符号与头文件依赖

| 类别 | 符号 | 说明 |
| --- | --- | --- |
| 枚举/结构 | `sched_policy_t`、`ads_task_param_t`、`ads_params_t`、`load_stats_t`、`scheduler_t`（不透明）、`sched_event_sink_t`、`scheduler_ops_t` | 公共契约；`job_t`/`job_state_t` 不导出（ADS 私有） |
| 常量 | `SCHED_MAX_TASKS`（16，与 `MAX_TASKS` 对齐）、`SCHED_MAX_INSTANCES`（4，建议值，评审可调） | 固定容量，无动态分配 |
| 公共函数 | `scheduler_create`、`scheduler_destroy`、`scheduler_get_ops`、`scheduler_collect_stats`、`scheduler_get_effective_param`、`scheduler_set_event_sink` | 工厂、查询、事件观察 |
| 操作表 | `scheduler_ops_t` 的 7 个函数指针：`init/on_release/pick_next/on_slice_end/on_job_complete/on_feedback/deinit` | 四种策略各自导出 |

- `scheduler.h` 只包含 `thermo_owl.h`、`task.h` 与标准整数/尺寸头；**不得**包含 `osal.h`、平台头、`runtime/` 头或 `ads/` 私有头。
- 沿用现有错误码，**不新增错误码**；不修改 `task_state_t`、`task_desc_t`、`task_sched_ops_t`。

### 6.2 公共函数语义

| 函数 | 成功 | 失败/边界 |
| --- | --- | --- |
| `scheduler_create(policy)` | 返回已清零的实例指针（来自静态池，未 init） | 非法 `policy` 或静态池耗尽返回 `NULL`；不动态分配 |
| `scheduler_destroy(s)` | 归还静态池（重复/`NULL` 安全） | — |
| `scheduler_get_ops(s)` | 返回对应策略的只读 `scheduler_ops_t *` | `s == NULL` 返回 `NULL` |
| `scheduler_collect_stats(s, now_ms, out)` | 填充 `load_stats_t` 并返回 `OWL_OK` | 参数空/未初始化返回 `OWL_ERR_PARAM` / `OWL_ERR_STATE`；只读不清零窗口 |
| `scheduler_get_effective_param(s, task_id, out)` | 返回当前生效参数（反馈后为调整值）并返回 `OWL_OK` | 非法 `task_id`/`out==NULL` 返回 `OWL_ERR_PARAM`；未初始化返回 `OWL_ERR_STATE` |
| `scheduler_set_event_sink(s, sink, user)` | 设置/清除（`sink==NULL`）事件回调并返回 `OWL_OK`；语义遵循 §4.3（同步回调、空即未订阅、不补发、不重入） | `s == NULL` 返回 `OWL_ERR_PARAM`；未初始化返回 `OWL_ERR_STATE` |

> 所有公共函数在回调执行期间被调用均属**重入违规**（§4.3），核心不保护。公共函数本身不产生事件。

### 6.3 策略操作表语义

> 统计计数严格按 §5.5；事件交付遵守 §4.3；`PREEMPT` 语义见 §5.6。

| 回调 | 语义与状态迁移 | 统计/事件 | 边界 |
| --- | --- | --- | --- |
| `init(s, tasks, n, cfg)` | 校验参数表与配置（含 §5.2 合法范围）；复制初始参数与有效参数；初始化堆/作业槽/统计；设置策略比较键；返回 `OWL_OK` | 清零窗口与累计统计，`next_job_id = 1` | 校验失败返回 `OWL_ERR_PARAM`，实例可安全 `destroy`；`cfg==NULL` 用 §5.2 默认参数（`budget_min_ms=0`、`period_max_ms=0`，不启用上下限；Q1 已确认） |
| `on_release(s, task_id, r)` | 释放新作业：窗口 `total_jobs++`，`job_id++`，`deadline = sat(r + D_i)`，`budget = 有效 B_i`，状态 `READY`。若同任务旧作业未达终态（READY/RUNNING）→ 旧作业转 `DROPPED`，按 §5.5 计 `miss_jobs++`、`dropped_jobs++`；ADS 抑制标记下新 LOW 作业 → 直接转 `DROPPED`（准入拒绝），计 `miss_jobs++`、`dropped_jobs++`；其余入堆。**同一作业每个计数器最多 +1** | 新作业先发 `RELEASE`；被积压覆盖的旧作业发 `MISS`；被准入拒绝的新作业在 `RELEASE` 后发 `MISS`（顺序见 §4.3） | 未初始化/未知 `task_id` 安全忽略且不计数；`r` 为驱动层给出的释放时刻 |
| `pick_next(s, now)` | ① 先清理所有 `now >= deadline` 且未达终态的作业 → 转 `DROPPED`（§5.5：`miss_jobs++`、`dropped_jobs++`，发 `MISS`）；② 按策略键从堆取首个候选（排除已终态/被抑制作业）；③ 状态置 `RUNNING`；返回 `task_id` 或 `-1` | ① 过期清理发 `MISS`；② 若返回的有效 `task_id != last_running_task`：`context_switches++`、对新选中发 `START`；若被换下的 `last_running_task` 对应作业仍为 `RUNNING` 未终态，则对其发 `PREEMPT`（逻辑抢占，§5.6）；③ 无候选返回 `-1`：不发事件、不改 `last_running_task`、不计切换 | 幂等：未发生执行记账/状态变化时重复调用不重复计切换、不重复发 `START`；`now` 为驱动层单调毫秒时刻；过期清理先于选作业 |
| `on_slice_end(s, task_id, slice_ms, now)` | 对 READY/RUNNING 有效作业：`executed_ms = sat_add(executed_ms, slice_ms)`（`uint64_t` 中间量）；首次记账可置 `RUNNING`；若 `executed_ms >= budget_ms` → 转 `OVERRUN`、出堆，按 §5.5 计 `overrun_jobs++` 且 `miss_jobs++`（`dropped_jobs` 不变） | 达预算时发 `OVERRUN`（不另发 `MISS`/`COMPLETE`） | `slice_ms==0`、未知/终态作业安全忽略且不计数；不在此处发 DONE；终态后再次调用不改统计 |
| `on_job_complete(s, task_id, now)` | 仅对 READY/RUNNING 且未过期的作业生效：置 `DONE`、出堆，按 §5.5 计 `completed_jobs++` | 发 `COMPLETE`（`exec_ms` 为累计执行量） | 对 `DONE/DROPPED/OVERRUN` 终态忽略，**不覆盖终态、不改统计**；`now >= deadline` 时先走过期清理语义（视为超时，不调本回调的 DONE 分支，由驱动层保证在截止时刻前完成再调用） |
| `on_feedback(s, stats)` | 所有策略必须实现：公共窗口重置（窗口计数清零、记录 `window_start = stats->now_ms`、队列长度采样清零）；ADS 策略再执行过载判定、压缩/恢复与抑制更新（严格按 §5.2 整数公式与恢复条件） | ADS 调整 `effective_params`、`suppressed`；恢复依赖 `recover_miss_th_pm`（可配置） | 不得阻塞/重入；`stats` 可为 NULL 时仅重置窗口 |
| `deinit(s)` | 清理实例运行状态 | — | 不释放非核心持有的资源（核心无动态内存） |

**策略排序键（最小堆比较）**

| 策略 | 比较规则（越靠前越优先） |
| --- | --- |
| `SCHED_FIFO` | `release_ms` 升序 → `job_id` 升序 |
| `SCHED_FIXED_PRIO` | `priority` 降序 → `release_ms` 升序 → `job_id` 升序 |
| `SCHED_EDF` | `deadline_ms` 升序 → `criticality` 降序 → `priority` 降序 → `release_ms` 升序 → `job_id` 升序 |
| `SCHED_ADS` | 与 EDF 相同基座，并叠加预算/准入/过载反馈（未过载且预算未耗尽时行为等价 EDF） |

**ADS 反馈行为细则（来源：`docs/ADS调度算法设计.md §3.5 / §6`，本次审查定稿）**

- **过载判定**：`utilization_pm > 1000` 或 `miss_rate_pm > miss_th_pm` 或 `ready_q_len > queue_th`（任一成立即过载）。
- **过载动作**（仅 `CRIT_LOW` 任务；`CRIT_MID`/`CRIT_HIGH` 的预算与周期不变）：
  1. 按 `priority` 升序对 `CRIT_LOW` 任务压缩预算（`alpha_pct`）与放大周期（`beta_pct`），公式、取整与约束严格按 §5.2“压缩”条款；每步后若 `utilization_pm > 1000` 停止本窗口后续压缩。
  2. 对全部 `CRIT_LOW` 任务置 `suppressed[i] = true`（过载准入抑制）：抑制期间该任务的**新释放**作业在 `on_release` 直接准入拒绝（§5.5 计 `miss_jobs++`、`dropped_jobs++`，发 `RELEASE` 后 `MISS`）；`CRIT_HIGH`/`CRIT_MID` 不受抑制。
  3. 帧合并（刷新类任务丢弃中间帧）涉及业务帧标识，**M2 第一批不实现**，留待第二批/M3 结合任务属性确认（§18）；第一批只实现准入拒绝与预算/周期调整。
- **恢复条件（可配置，本次定稿）**：`recover_miss_th_pm`（默认 20 = 0.02）是 `ads_params_t` 的可配置参数；**连续** `recover_windows`（默认 3）个反馈窗口**同时**满足 `utilization_pm < recover_th_pm`（默认 800）且 `miss_rate_pm < recover_miss_th_pm`（默认 20）。任一窗口不满足立即将连续计数清零；达到连续窗口数后进入恢复态。
- **恢复动作**（处于恢复态的每个反馈窗口执行一步，按 §5.2“恢复”整数公式）：
  1. 清除全部 `suppressed[i]`（恢复准入）；
  2. 按 `priority` 升序对有效预算 < 初始预算或有效周期 > 初始周期的 `CRIT_LOW` 任务回补：预算 `ceil(B_i * recover_step_pct / 100)` 且 `<= B0_i`；周期 `ceil(P_i * 100 / recover_step_pct)` 且 `>= P0_i`；`B_new <= P_new`、`utilization_pm <= 1000` 约束按 §5.2；
  3. 若回补后某任务有效参数已回到初始值且 `utilization_pm < recover_th_pm`，清除该任务的恢复态；若任一恢复步骤会令 `utilization_pm > 1000` 则停止本窗口恢复。
- 所有恢复/压缩均写入 `effective[]`，不回写 `initial[]`、`task_desc_t` 或统计历史。

---

## 7. 调度器内部数据结构（规划 `firmware/ads/sched_internal.h`）

`struct scheduler` 对调用方不透明，内部由**静态实例池**（`SCHED_MAX_INSTANCES`）与固定数组（`SCHED_MAX_TASKS`）组成，**不使用 malloc**。

| 分类 | 字段（规划） | 说明 |
| --- | --- | --- |
| 实例状态 | `policy`、`initialized`、`task_count`、`ops` | 策略类型、初始化标志、实例绑定的操作表 |
| 参数 | `cfg`（`ads_params_t`）、`initial[SCHED_MAX_TASKS]`、`effective[SCHED_MAX_TASKS]`、`suppressed[SCHED_MAX_TASKS]` | 初始参数用于恢复封顶；有效参数供调度与反馈调整；抑制标记用于 ADS 准入 |
| 作业槽 | `jobs[SCHED_MAX_TASKS]`（`job_t`） | 每任务一个活动作业槽（或 FREE） |
| 最小堆 | `heap[SCHED_MAX_TASKS]`（任务索引）、`heap_pos[SCHED_MAX_TASKS]`（堆内位置，-1 不在堆）、`heap_size` | 固定容量，支持 O(log n) 插入/删除/更新 |
| 运行状态 | `last_running_task`、`next_job_id`、`strategy_cmp`（比较函数） | 切换统计、作业编号、策略排序键 |
| 窗口统计 | `window_start_ms`、窗口 `total/completed/miss/overrun/dropped`、`q_len_acc`、`q_len_samples`、`context_switches` | 窗口计数由 `on_feedback` 重置；切换数为累计值 |
| 事件输出 | `event_sink`、`event_user` | 默认 NULL；同步回调 |

- **内存目标（Q2 已确认，项目负责人，2026-12-28）**：调度器元数据按**单实例**限制：`sizeof(sched_impl_t) <= 2048 B`；`SCHED_MAX_INSTANCES = 4`；四个实例的元数据预算合计不超过 8192 B（`SCHED_METADATA_BUDGET_BYTES = 8192`）；该口径不是整个模块总计 2 KB。其他模块静态数据、测试数据单独核算，不混入单实例大小。详见 §7.1/§7.2 与 §18.2。
- **幂等与防御**：所有回调对未初始化、未知 `task_id`、空指针、终态作业的调用安全忽略或返回参数错误。
- **无锁**：核心不加锁、不阻塞；由驱动层保证单线程串行调用。

### 7.1 容量核算与静态断言（Q2 已确认：单实例 ≤ 2048 B，4 实例合计 ≤ 8192 B）

按 §7 全字段设计估算（`ads_task_param_t` 约 24 B/任务、`job_t` 约 36 B/任务；64 位指针 8 B、32 位目标约 4 B；下表为含对齐的估算范围，**最终以编译实测 `sizeof` 为准，不得把估算当结论**）：

| 组成 | 单实例估算（字节） |
| --- | --- |
| `ads_params_t cfg` | ~32 |
| `initial[16]` + `effective[16]`（24 × 16 × 2） | 768 |
| `suppressed[16]`（字节数组） | 16 |
| `jobs[16]`（`job_t` 约 36 B × 16） | 576 |
| 最小堆 `heap[16]`、`heap_pos[16]`、`heap_size` | ~68 |
| 实例状态与运行状态（`policy/initialized/task_count/ops/strategy_cmp/last_running_task/next_job_id` 等） | ~32–48 |
| 窗口/累计统计（`window_start_ms` + 5 项计数 + 队列长度采样 + `context_switches`） | ~40 |
| 事件 `event_sink` + `event_user` | 8–16 |
| **单实例合计（含对齐余量）** | **约 1.5–1.7 KB（估算）** |
| **× `SCHED_MAX_INSTANCES = 4`** | **约 6.0–6.8 KB（估算）** |

**核算结论**：

1. **单实例限制（Q2 已确认：单实例 ≤ 2 KB，不是整个模块总计）**：全字段估算约 1.5–1.7 KB，小于 2048 B，但余量仅约 0.3–0.5 KB，**不能仅凭本文档断言满足**；M2-1A 必须以 C11 `_Static_assert` 和实际 `sizeof(sched_impl_t)` 实测验证（Windows x64 与 32 位目标各测/估算一次），并输出实测值。
2. **多实例合计**：`SCHED_MAX_INSTANCES = 4`，四个实例的元数据预算合计不超过 8192 B（4 × 2048 B，`SCHED_METADATA_BUDGET_BYTES = 8192`）；按估算约 6.0–6.8 KB ≤ 8192 B，但仍以 `sizeof(sched_impl_t) * SCHED_MAX_INSTANCES <= 8192` 的编译期断言与实测为准。其他模块静态数据、测试数据单独核算，不得混入单实例大小。
3. **超限处理（强制）**：若实际 `sizeof(sched_impl_t) > 2048 B`（或四实例合计 > 8192 B），**必须报告超限的具体字段、类型、偏移与大小**（含对齐分析）并停止该阶段验收，由项目负责人决定处置方案；不允许绕过/删除/弱化静态断言，不允许擅自降低 `SCHED_MAX_INSTANCES`（保持 `SCHED_MAX_INSTANCES = 4`）或 `SCHED_MAX_TASKS`。如获确认调整字段布局，须同步更新 §7、接口规范 §4 与验收记录。
4. `SCHED_MAX_TASKS = 16`（与 `MAX_TASKS` 对齐）与 `TASK_ID_COUNT = 9` 不冲突（16 ≥ 9）；它是 768 + 576 字节的乘数，属于字段布局设计范围，任何调整须按第 3 条先报告并获确认。

### 7.2 实施期静态断言与实测要求（M2-1A 必须完成）

- 定义字节上限常量（Q2 已确认，定稿）：`SCHED_IMPL_MAX_BYTES = 2048u`（单实例上限）、`SCHED_METADATA_BUDGET_BYTES = 8192u`（`SCHED_MAX_INSTANCES = 4` 时四实例元数据预算合计，= 4 × 2048 B；不是全模块 2 KB 总量）并做 C11 编译期断言：
  - 单实例：`_Static_assert(sizeof(sched_impl_t) <= SCHED_IMPL_MAX_BYTES, "sched_impl_t exceeds 2048 B per-instance budget");`
  - 四实例合计：`_Static_assert(sizeof(sched_impl_t) * SCHED_MAX_INSTANCES <= SCHED_METADATA_BUDGET_BYTES, "scheduler metadata exceeds 8192 B total budget");`
  - 其他模块静态数据、测试数据单独核算，不计入 `sizeof(sched_impl_t)`，也不得混入上述常量。
- 在测试/验收记录中**实际输出** `sizeof(sched_impl_t)`、`sizeof(sched_impl_t) * SCHED_MAX_INSTANCES` 与断言结果，并注明编译器与目标架构；禁止只在文档写“满足”。
- 若实测超限（单实例 > 2048 B 或四实例合计 > 8192 B）：**必须报告具体字段、类型、偏移与大小（含对齐分析）**，不得绕过静态断言，不得擅自降低 `SCHED_MAX_INSTANCES`（固定为 4）或 `SCHED_MAX_TASKS`；由项目负责人决定处置方案（可参考的字段精简方向：① `initial[]`/`effective[]` 只存可变字段（`budget_ms`、`period_ms`）；② `job_t` 去掉可由 `task_id` 查得的冗余字段（`priority`/`criticality`）），经确认后同步更新 §5/§6/§7、接口规范 §4 与该批验收记录。
- 实例池使用约束：同一实例同一时刻只能由一个驱动线程使用；`SCHED_MAX_INSTANCES` 固定为 4，四策略测试均须覆盖，不得因任何原因缩减实例数量。

### 7.3 参数与数据校验的补充（与 §5.2 配套）

- `ads_params_t` 各字段合法范围见 §5.2；`init` 校验失败一律返回 `OWL_ERR_PARAM`，不部分初始化（失败后可安全 `destroy`）。其中 `budget_min_ms = 0` 与 `period_max_ms = 0` 均为合法正式默认值，表示不启用对应上下限约束（Q1 已确认）；非零值按 §5.2 范围校验。
- `ads_task_param_t` 校验：`n` 在 `1..SCHED_MAX_TASKS`；`tasks != NULL`；`task_id` 属于 `1..TASK_ID_COUNT`、不重复；`period_ms >= 1`；`1 <= deadline_ms <= period_ms`；`1 <= budget_ms <= period_ms`；`0 <= priority <= 31`；`criticality` 为枚举合法值。任一不满足返回 `OWL_ERR_PARAM`。
- `deadline_ms`/`release_ms` 运算饱和规则与溢出保护见 §5.2。

## 8. 调度核心与真实执行层的关系（M2 第二批）

> 本节为设计说明。`firmware/runtime/sched_exec.h/.c` **本阶段不创建**，第二批实施。

### 8.1 定位与边界

- **真实执行层**（规划 `firmware/runtime/sched_exec.h/.c`）是调度核心在真实 Windows 环境下的**唯一驱动者**：它负责产生释放时刻、调用 `scheduler_ops_t`、按 `pick_next` 的结论调用任务入口、以 `osal_time_now_ms()` 计量耗时并回填统计。
- 调度核心（`include/scheduler.h` + `firmware/ads/`）**不知道**线程、OSAL、任务入口的存在；真实执行层**不实现**任何调度策略，仅按 §4.3 的调用顺序驱动核心。
- 真实执行层**不修改** M1 任何文件（D10）：不接入 `main_windows.c`、不改 `task_manager.c/.h`、`task_runtime.c/.h`、`task_config.c/.h`、原有测试、现有错误码与 `task_state_t`。
- 按 D5，真实执行层是**独立的执行线程**，**不以 `SchedulerTask` 作为载体**，也不复用 `task_manager` 的每任务线程模型；`SchedulerTask` 仍只是九个业务任务之一。

### 8.2 作业入口与参数来源

| 数据 | 来源 | 说明 |
|---|---|---|
| 任务入口 `entry` / `arg` / `stack_bytes` | `task_config_get(task_id_t)` 返回的 `task_desc_t` | M1 阶段入口为占位实现，业务体在 M3 接入；执行层拿到的仍是函数指针 |
| 作业参数 `ads_task_param_t` | ADS 自有静态配置表（第二批在 `sched_exec.c` 内或独立 `ads_task_config.c`） | `budget_ms` 等**不来自 `task_desc_t`**（D4）；`period_ms/deadline_ms/priority/criticality` 可取自配置表 |
| 策略与参数 `ads_params_t` | 执行层配置结构/函数参数 | 默认值与 §5.2 一致 |
| 测试注入入口 | 可选：执行层支持传入 `entry` 覆盖表 | 仅用于集成测试，不改变生产默认路径 |

### 8.3 执行线程主循环（第二批设计）

```
sched_exec_init(cfg):
    校验 cfg（策略合法、任务数 1..SCHED_MAX_TASKS、入口存在）
    s = scheduler_create(cfg->policy)
    scheduler_set_event_sink(s, sink, user)            // 可选观测
    ops = scheduler_get_ops(s); ops->init(s, params, n, &cfg->params)
    next_release[i] = cfg->start_ms（默认 0，启动后首轮立即错峰释放，错峰规则待确认）
    osal_thread_create(exec_thread, ctx)

exec_thread:
    while (!stop_flag):
        now = osal_time_now_ms()
        对每个任务 i：若 now >= next_release[i]：
            ops->on_release(s, task_id_i, next_release[i])
            next_release[i] += period_ms_i（落后超过一个周期时逐周期补齐，不跳周期）
        now = osal_time_now_ms()
        tid = ops->pick_next(s, now)
        if (tid 无作业可运行):
            sleep_until(最近下一释放时刻 或 反馈窗口边界，上限 ~10ms 轮询)
            continue
        记录 START（由事件 sink 输出）
        t0 = osal_time_now_ms()
        entry(arg)                                     // 整函数执行，不可中途抢占，不产生 PREEMPT
        t1 = osal_time_now_ms()
        slice = t1 - t0（至少 1 ms，用于统计）
        ops->on_slice_end(s, tid, slice, t1)
        ops->on_job_complete(s, tid, t1)
        若 t1 >= 反馈窗口边界：
            scheduler_collect_stats(s, t1, &stats)
            ops->on_feedback(s, &stats)
    osal_thread_join / 停止回收
sched_exec_deinit(): ops->deinit(s); scheduler_destroy(s)
```

- **不可抢占的如实处理**：`entry(arg)` 一旦开始必须整函数返回；`quantum_ms` 在真实路径**不产生中途抢占**。分片长度仅作为 `on_slice_end` 的计量增量；若 `exec_ms >= 剩余预算`，`on_slice_end` 触发 `OVERRUN`，随后 `on_job_complete` 不覆盖该状态。接口语义与仿真一致，但真实路径的“抢占点”只可能出现在函数返回之后（对应 D2、D3）。
- **释放补齐**：`next_release` 落后于当前时间超过一个周期时，仍逐周期调用 `on_release`（即使作业会被积压丢弃），保证 miss/丢弃统计真实反映过载，而不是静默跳过周期。
- **停止与回收**：停止标志在作业之间检查；正在执行的 `entry` 不打断（不调用 `TerminateThread`）；线程经 OSAL 创建/回收，遵守平台抽象硬约束（执行层允许调用 OSAL，核心禁止）。
- **统计与输出**：每 `feedback_window_ms` 采集一次 `load_stats_t` 并调用 `on_feedback`；`RELEASE/START/COMPLETE/MISS/OVERRUN` 事件经 `sched_event_sink_t` 同步交出（按 §4.3 事件交付契约），由使用方决定打印或落盘（落盘格式与实验 CSV 一致留第三批脚本统一）。**真实执行层永不产生 `PREEMPT`**（§5.6）：作业之间只产生 `START` 并计 `context_switches`，不得把真实层描述为函数执行中途抢占；驱动层记录/报告时须注明该限制。
- **统计口径**：所有计数与事件遵循 §5.5/§5.6：预算耗尽经 `on_slice_end` 记 `OVERRUN`（`miss_jobs+1`、`overrun_jobs+1`，不计 `dropped_jobs`），随后 `on_job_complete` 不覆盖；截止期超时与积压覆盖均经核心 `MISS` 记 `miss_jobs+1`、`dropped_jobs+1`。

### 8.3a 真实执行层与事件/统计契约核对要点（M2 第二批验收时执行）

- 事件 sink 设置在 `init` 之后、启动线程之前；sink 内仅拷贝 `exec_log_t` 值到自有缓冲（真实层不实现异步派发队列，落盘由测试/使用方处理）；不得在 sink 内调用调度器接口。
- 驱动层保证每窗口只调用一次 `scheduler_collect_stats` + `on_feedback`；`on_feedback` 后窗口计数清零由核心完成，执行层不直接修改核心统计。
- 实际 `exec_ms` 经 `on_slice_end` 一次性记账；核心据累计值判定 `OVERRUN`，驱动层随后仍调用 `on_job_complete`（核心对终态安全忽略）。

### 8.4 与 `task_sched_ops_t` 的可选观测适配（不默认启用）

- D6：`task_sched_ops_t` 保留原接口，**仅可作观测适配**，不承担 ADS 调度决策。
- 若 M3 需要观察 M1 每任务线程的 ready/done 事件，可另写一个**独立的适配器**通过 `task_manager_set_scheduler` 注册：`on_task_ready` 仅记录时间戳并恒返回 `OWL_OK`，`on_task_done` 记录耗时；适配器**不得**调用 `scheduler_ops_t` 做准入拒绝。
- 已知限制：M1 各任务线程会**并发**进入回调，适配器必须自备互斥或仅做无锁计数；`task_manager_set_scheduler` 在 `g_inited` 后直接赋值无锁，约定仅在启动前设置。该适配器**不属于 M2 必需交付**，是否在 M3 启用列入待确认（§18）。

## 9. 调度核心与离散事件仿真器的关系（M2 第三批）

> 本节为设计说明。`firmware/ads/sim/` **本阶段不创建**，第三批实施。

### 9.1 定位

- 仿真器是 `docs/调度实验方案.md §5` 所述的单线程虚拟时钟事件驱动程序的工程落地，目录规划 `firmware/ads/sim/`（建议 `sim_main.c` + `sim_core.c/.h`），作为**算法性能对比的主要依据**（D3）。
- 仿真器**复用**同一套调度核心与 `scheduler_ops_t`：FIFO/FP/EDF/ADS 四组策略均通过 `scheduler_create(policy)` 取得，禁止仿真器内另写一套策略逻辑（保证“真实路径与仿真路径共享调度核心”）。
- 仿真器不依赖 OSAL、线程、墙钟、动态内存与 M1 runtime；输入为任务集与参数，输出为逐作业 CSV 与汇总指标。

### 9.2 事件循环（与实验方案 §5 对齐）

1. 初始化：构造 `ads_task_param_t[]`（含 `budget_ms`），`ops->init`；按 `period_ms` 生成 [0, `duration_ms`) 内的释放事件（释放相位由配置给出或默认 0）。
2. 主循环：取 `t = 最早事件时刻`；处理 `t` 时刻全部事件（释放/执行结束/分片到期/窗口边界）：
   - 释放：按 **释放时刻、task_id** 顺序调用 `on_release(s, task_id, t)`（与实验方案一致；同刻多任务顺序使结果可复现）。
   - 反馈窗口边界：`scheduler_collect_stats(s, t, &stats)` → `on_feedback(s, &stats)`。
   - 选作业：`tid = ops->pick_next(s, t)`；若无 → 跳到下一事件。
   - 计算 `delta = min(quantum_ms, budget_left, 下一事件时刻 - t, duration_ms - t)`；记录 `[t, t+delta)` 区间；仿真层按 §5.6 在 sink 中输出事件（`START` 仅在该作业本次成为被选作业时产生）。
   - `delta` 结束：调用 `on_slice_end(s, tid, delta, t+delta)`；若本次分片耗尽预算 → `OVERRUN` 已由核心标记（事件 `OVERRUN`，并计入 `miss_jobs`/`overrun_jobs`，不计 `dropped_jobs`）；若本次分片未耗尽预算且作业执行时间 `ET_i` 到（虚拟执行时间累计达 `ET_i`）→ `on_job_complete(s, tid, t+delta)`（事件 `COMPLETE`）；否则回到选作业步骤（同一时刻继续选中未完成作业）。
   - **逻辑抢占（PREEMPT）**：仿真仅在核心逻辑层产生 `PREEMPT`——`pick_next` 返回的 `task_id` 与上次运行作业不同且上次作业仍为 `RUNNING` 未终态时（例如分片到期让出、更高优先级/更早截止作业就绪、释放事件触发重选）；同任务继续运行或上次作业已终态则不产生。该事件是**调度层逻辑抢占/分片让出重调度**，不表示真实 `task_entry` 函数被中途打断（§5.6）。
   - **同刻多事件的固定顺序**：释放事件先按 `(release_ms, task_id)` 调用 `on_release`，随后处理窗口边界（若有），再调用 `pick_next`；同一时刻的事件处理顺序使输出可复现。
3. 终止：`t >= duration_ms` 或事件队列空；`ops->deinit`；输出 CSV 与指标。
4. **确定性**：固定 `seed` 生成执行时间抖动 `ET_i ∈ [0.6·B_i, 1.0·B_i]`（分布/取值方式按实验方案 §4 待确认项）；无随机种子的路径中一切排序以 `(release_ms, job_id)` 决定，结果可逐字节复现。

### 9.3 配置与输出

- 场景配置：第二批前仅有 `experiments/configs/task_set_s2_medium.json`；仿真器读取配置的**实现方式**（最小 JSON 子集解析 vs C 静态配置表）留第三批评审，**第一批不做 JSON 解析**（D8）。
- 输出 CSV 字段严格按 `docs/调度实验方案.md §5.1`：`job_id, task_id, policy, release_ms, deadline_ms, start_ms, started, finish_ms, exec_ms, budget_ms, wait_ms, response_ms, status, censored, missed, overrun`；文件命名 `experiments/results/{scenario}_{policy}_seed{seed}.csv`。`duration_ms` 边界仍未终结的作业为右删失，记录 `status=censored,censored=1`，不调用调度核心终态回调且不生成 MISS/COMPLETE/OVERRUN；Miss/OVERRUN 分母按 §5.5 仍为所有已释放作业。
- 汇总指标与实验报告结构按实验方案 §6/§7；脚本 `scripts/run_experiments.bat`、`experiments/analyze.py`、报告 `experiments/reports/调度实验报告.md` 同属第三批交付（S1–S4 参数未核对前不得编码补全场景数值）。

## 10. 时间模型

| 维度 | 真实执行层时间模型 | 离散事件仿真器时间模型 |
|---|---|---|
| 时钟 | `osal_time_now_ms()`，毫秒级墙钟 | 虚拟毫秒时钟（整数 `uint64_t`），由事件队列推进 |
| 推进方式 | 线程 sleep/轮询，受 Windows 调度粒度影响 | 直接跳到下一事件时刻，无空转 |
| 最小粒度 | 墙钟 1 ms 名义，实际线程唤醒常为 ~1–15 ms 抖动 | 1 虚拟毫秒（`quantum_ms`） |
| 抢占点 | 仅函数返回后；`entry` 整函数不可抢占，**永不产生 `PREEMPT` 事件** | 每个 `quantum_ms` 或作业完成/释放事件处；被换下且仍 `RUNNING` 的作业产生**逻辑 `PREEMPT` 事件**（§5.6） |
| 释放触发 | 实时比较 `now >= next_release`，落后逐周期补齐 | 释放事件按精确时刻触发 |
| 执行时间 | 实测墙钟耗时（含 OS 开销与测量误差） | 由 seed 生成的抖动模型 `ET_i`，可控可复现 |
| 主要用途 | **集成验证**（核心在真实线程/OSAL 下可运行、统计路径打通） | **算法性能对比主依据**（miss 率、响应、过载反馈效果） |

口径说明：
- 两路时间模型共享同一调度核心，策略语义、状态转移、统计口径完全一致；**事件语义差异仅限 `PREEMPT`**：仿真路径允许逻辑 `PREEMPT`（分片让出/重选其他作业），真实执行层永不产生 `PREEMPT`（只体现为 `START` 与 `context_switches`），两路均支持六类事件枚举中的其余五类。差异只在“谁驱动核心”和“时间从哪来”，因此仿真结论用于算法对比，真实层结论只证明可集成，二者不混用数值直接比较。
- 真实层因整函数不可抢占，其 `exec_ms` 可能大于 `quantum_ms`，在 `on_slice_end` 一次性计入；ADS 的过载抑制与 LOW 压缩依然按窗口生效，但响应时间改善可能不如仿真明显，需在实验报告中注明该限制（对应 D2）。
- 两路 `now_ms` 均为单调递增；仿真虚拟时钟无溢出问题，真实层沿用 `osal_time_now_ms` 的既有回绕语义，长时间运行回绕比较需按无符号差值处理。

## 11. 预算、截止期、关键度与过载反馈的归属

| 要素 | 归属位置 | 是否参与反馈调整 | 说明 |
|---|---|---|---|
| 预算 `budget_ms` | `ads_task_param_t`（ADS 配置表） | 是（仅 LOW 有效预算被压缩/恢复） | 不写入 `task_desc_t`（D4）；`job_t.budget_ms` 在释放时拷贝**当前有效值** |
| 截止期 `deadline_ms` | `ads_task_param_t` | 否 | `job_t.deadline_ms = release_ms + deadline_ms`，隐含 D=P；ADS 不修改绝对截止期 |
| 周期 `period_ms` | `ads_task_param_t` | 是（仅 LOW 有效周期可被放大） | 影响后续释放间隔，不修改已释放作业 |
| 关键度 `criticality` | `ads_task_param_t`（与 `task_desc_t` 一致） | 否 | HIGH 任务受保护：不压缩预算/周期、不被丢弃；LOW 任务可被丢弃或压缩 |
| 优先级 `priority` | `ads_task_param_t`（与 `task_desc_t` 一致） | 否 | 仅 FP 策略与 ADS 排序的次级键；LOW 压缩排序键 |
| 有效参数 `effective[]` | 调度核心内部（`sched_impl_t`） | 反馈写入 | 初始等于 `initial[]`；`scheduler_get_effective_param` 只读导出；恢复可回补至初始上限 |
| 过载抑制 `suppressed[]` | 调度核心内部 | 反馈写入 | 抑制期间拒绝新 LOW 作业（准入拒绝，该作业 `miss_jobs+1`、`dropped_jobs+1`，见 §5.5）；HIGH 不受影响；恢复态清除抑制 |
| 负载统计 `load_stats_t` | 调度核心窗口计数 → 输出结构 | 反馈输入 | 统计口径见 §5.5；窗口计数在 `on_feedback` 后由核心清零，`window_ms` 起始时刻推进（§5.4） |
| 线程状态/任务描述 | M1 `task_state_t` / `task_desc_t` | **不扩展** | 不新增字段、不新增错误码、不改 M1 源码与测试（D10） |

- **反馈闭环归属**：统计采集、过载判定、参数压缩/恢复全部在调度核心内完成，由 `on_feedback` 触发；真实执行层与仿真器只负责按窗口边界采集并调用，不自行判定过载。
- **数据流**：静态配置 `ads_task_param_t[]` → 核心 `initial[]` → 反馈修改 `effective[]` → 作业释放拷贝进 `job_t` → 仿真/真实按 `job_t` 计量。任何层都不得回写 M1 的 `task_desc_t`。

## 12. 风险说明

### 12.1 必须随方案接受的五项风险

| # | 风险 | 影响 | 应对与边界 |
|---|---|---|---|
| R1 | `task_entry_t` 为整函数入口，**不可中途抢占** | 真实路径无法按 1 ms 分片抢占，响应时间改善有限；高优先级任务需等待当前函数返回 | D2/D3：不宣称函数级抢占；仿真作为算法对比主依据；真实层仅集成验证；接口以 `on_slice_end` 承载实际耗时，语义对两路一致 |
| R2 | Windows 线程调度精度与计时粒度 | sleep/唤醒抖动可达数毫秒至十余毫秒，`quantum_ms=1` 在真实路径无实际分片意义 | 真实路径仅做集成验证与统计路径检查；不在真实层调参；实验数值以仿真为准 |
| R3 | `task_sched_ops_t` 回调并发与非原子设置 | 多个 M1 任务线程并发进入 `on_task_ready/on_task_done`；`task_manager_set_scheduler` 在初始化后赋值无锁 | D6：不作为 ADS 核心；若启用观测适配器必须自备互斥或仅无锁计数，且启动前设置；默认不启用 |
| R4 | 管理器内部 ID 与 `task_id_t` 映射 | `task_manager` 内部 ID 为注册自增（`g_next_id`），与 `task_id_t` 1..9 不同；预注册时偏移（T02 测试显示 i+1） | ADS 统一使用 `task_id_t`（1..9），入口与配置经 `task_config_get`/`task_config_manager_id` 映射；ADS 核心不接触管理器内部 ID |
| R5 | 真实路径与仿真路径若各写策略会分叉 | 算法对比结论与真实行为不一致，失去实验意义 | 强制共享 `scheduler_ops_t` 核心（D1）；两路只做“驱动层”，不实现策略；回归测试对同一输入断言两路事件序列一致（第三批） |

### 12.2 工程约束类风险与对策

| # | 风险 | 对策 |
|---|---|---|
| R6 | 静态池/内存预算超限（Q2 已确认：单实例 ≤ 2048 B，4 实例合计 ≤ 8192 B） | Q2 已确认单实例口径（非全模块总量）；M2-1A 落 C11 `_Static_assert`（`sizeof(sched_impl_t) <= SCHED_IMPL_MAX_BYTES` 与 `sizeof(sched_impl_t) * SCHED_MAX_INSTANCES <= SCHED_METADATA_BUDGET_BYTES`）并实测输出 `sizeof`；其他模块静态/测试数据单独核算；若实测超限，必须报告具体字段和大小（含对齐分析），不得绕过断言或擅自降低 `SCHED_MAX_INSTANCES=4`/`SCHED_MAX_TASKS`；禁止 `malloc` |
| R13 | 统计口径重复计数或遗漏（DROPPED/OVERRUN/MISS） | §5.5 给出唯一统计表与“每计数器每作业最多 +1”规则；各策略共享核心统计实现；M2-1B/1C/1D 测试覆盖六种情形及终态重复回调不改计数 |
| R14 | 事件回调重入/保存临时指针/阻塞导致核心状态异常或丢事件 | §4.3 明确契约：同步恰好一次、`sink==NULL` 视为未订阅、事件指针仅回调期有效、禁止回调内调用任何调度器公共接口与策略回调；测试用“回调内拷贝值+计数”模式验证；核心不做递归保护（违反属调用方错误） |
| R15 | Q4 授权的构建配置修改导致 M1 构建目标/测试语义变化 | 构建配置修改严格限于 Q4 授权范围（新增 ADS 源文件编译配置、新增 `test_scheduler` 目标、接入现有构建/测试流程、保留 M1 原目标/测试/执行语义）；禁止修改 M1 Runtime 源码、原有 M1 测试逻辑、将 ADS 接入 M1 Runtime、提前创建真实执行层/仿真器/JSON 解析；M2-1D 执行 M1 既有测试回归并核对目标/测试语义不变 |
| R7 | 定点比例口径不一致（`_pct` 与 `_pm`） | 字段命名显式带单位；比例运算统一用整数（`_pct` 为百分数整数，`_pm` 为千分比整数）；测试覆盖边界取整 |
| R8 | 浮点/时间依赖导致不可复现 | 核心不做浮点；仿真虚拟时钟 + 固定 seed；同刻事件按 `(release_ms, job_id)` 确定性排序 |
| R9 | 第一批改动波及 M1（含构建配置） | 新增 ADS 文件独立目录；不改 M1 Runtime 源码与 M1 既有测试逻辑；Q4 授权的构建配置修改仅限新增 ADS 编译配置、新增 `test_scheduler` 目标、接入现有构建/测试流程并保留 M1 原目标/测试/执行语义；以“M1 源码与既有测试零改动 diff 检查 + 既有测试全过 + M1 目标/测试语义不变”为验收硬门槛 |
| R10 | S1/S3/S4 等未确认参数被臆造 | 文档明确标注“待确认”（Q3、Q5–Q12）；未核对前不补场景数值；`budget_min_ms`/`period_max_ms` 已确认为默认 0，不得编造其他默认值（D9、Q1） |
| R11 | 刷新型任务帧合并与 LOW 丢弃的语义依赖业务标识 | 第一批仅保留核心接口与参数位，具体帧合并标识/归属待业务确认（§18），不阻塞核心编码 |
| R12 | `sched_exec` 线程若调用 `TerminateThread` 会破坏状态 | 停止仅在作业间检查标志并正常退出线程，不调用 `TerminateThread`；遵循平台抽象硬约束 |

## 13. M2 第一批详细范围与验收（拆分为 M2-1A / M2-1B / M2-1C / M2-1D）

> 本批**只做**：`scheduler.h` 接口契约落地、ADS 类型、调度器内部结构、最小堆、四策略纯逻辑、独立单元测试、M1 兼容性回归，以及 Q4 授权范围内的构建配置接入（新增 ADS 编译配置、新增 `test_scheduler` 测试目标、接入现有构建/测试流程）。
> 本批**不做**：真实执行层 `sched_exec`、仿真器 CLI、JSON 解析、实验脚本/分析/报告、任何 M1 Runtime 源码或 M1 既有测试逻辑改动、将 ADS 接入 M1 Runtime、帧合并（M2 第一批不实现）。
> 最终交付范围不变，内部实施顺序拆分为四个可独立验收的子阶段；前一子阶段验收通过后方可进入下一子阶段，全部通过后视为 M2 第一批完成。Q1/Q2/Q4 已由项目负责人确认（§18.2），第一批编码无待确认阻塞项。

### 13.1 子阶段总览

| 子阶段 | 范围 | 主要交付 | 前置与阻塞 |
| --- | --- | --- | --- |
| **M2-1A** | 公共接口、数据结构、静态实例池、最小堆和基础测试 | `scheduler.h`、`ads_types.h`、`sched_internal.h`、`sched_heap.c`、`sched_core.c`（+可选 `sched_common.c`）、`test_scheduler.c` 基础测试、Q4 授权范围的构建配置接入 | 容量口径已确认（Q2：单实例 ≤ 2048 B、`SCHED_MAX_INSTANCES=4`、四实例合计 ≤ 8192 B）；1A 落 C11 静态断言并实测 `sizeof`；超限须报告具体字段和大小，不得绕过断言或擅自降低实例数；无待确认阻塞 |
| **M2-1B** | FIFO、固定优先级、EDF 策略及测试 | `sched_fifo.c`、`sched_fp.c`、`sched_edf.c`、测试组 T-FIFO/FP/EDF | M2-1A 验收通过 |
| **M2-1C** | ADS 策略、过载反馈、LOW 任务压缩和恢复机制及测试 | `sched_ads.c`、测试组 T-ADS-OVERLOAD/RECOVER/OVERFLOW、溢出保护测试 | `budget_min_ms`/`period_max_ms` 默认值已确认为 0（Q1 已确认，非阻塞）；M2-1A/1B 验收通过 |
| **M2-1D** | 完整边界测试、M1 兼容性回归和正式验收 | `test_scheduler.c` 补全、边界用例、M1 回归、`sizeof` 实测输出、构建配置授权范围核对（Q4）、第一批正式验收记录 | M2-1B、M2-1C 验收通过 |

- 每个子阶段均须遵守 §13.8 红线；不得以拆分为由提前写入后续子阶段功能，或减少策略/测试覆盖。
- Q1 已确认（`budget_min_ms = 0`、`period_max_ms = 0` 为正式默认值），M2-1C 无参数确认阻塞；Q2/Q4 已确认，M2-1A 可在收到编码指令后直接按本清单实施。

### 13.2 建议文件结构（新增 ADS 文件；构建配置按 Q4 授权修改）

```
firmware/include/scheduler.h        # 公共契约（接口规范 v0.4），仅依赖 thermo_owl.h、task.h 与标准头
firmware/ads/ads_types.h           # job_t / job_state_t（ADS 私有）
firmware/ads/sched_internal.h      # scheduler 内部结构、静态池、工具声明
firmware/ads/sched_heap.c          # 最小堆（插入/弹出/调整/定位）【M2-1A】
firmware/ads/sched_core.c          # scheduler_create/destroy/get_ops/collect_stats/get_effective_param/set_event_sink、init 公共校验、实例池、事件派发与统计辅助【M2-1A】
firmware/ads/sched_common.c        # 可选：策略共享的排序比较键/过期清理/统计辅助【M2-1A】
firmware/ads/sched_fifo.c          # FIFO 策略操作表【M2-1B】
firmware/ads/sched_fp.c            # 固定优先级策略操作表【M2-1B】
firmware/ads/sched_edf.c           # EDF 策略操作表【M2-1B】
firmware/ads/sched_ads.c           # ADS 策略（窗口反馈、压缩/恢复、抑制）【M2-1C】
firmware/tests/test_scheduler.c    # 独立单元测试（1A 基础 → 1B/1C 策略 → 1D 补全）
```

- 文件命名统一：策略实现文件名采用 `sched_fifo.c` / `sched_fp.c` / `sched_edf.c` / `sched_ads.c`（接口规范 §4 原写的 `sched_fixed_prio.c` 同步改为 `sched_fp.c`）；若实施评审改选其他命名，须同步更新本节与接口规范 §4/§13。
- 构建接入（**Q4 已授权，项目负责人确认**）：M2 第一批允许修改 `CMakeLists.txt` 与必要的 Windows 构建脚本（如 `scripts/build_windows.bat`），授权范围仅限：① 新增 ADS 源文件编译配置；② 新增 `test_scheduler` 测试目标；③ 将新测试接入现有构建与测试流程；④ 保留原有 M1 构建目标、测试目标和执行语义。**禁止**：修改 M1 Runtime 源码；修改原有 M1 测试逻辑；将 ADS 接入 M1 Runtime；提前创建真实执行层、仿真器或 JSON 解析功能。构建配置修改不得改变 M1 目标的编译参数、输出与测试行为；M2-1D 回归核对。
- 目录与文件命名以实施前评审为准，但须保持“核心在 `firmware/ads/`、公共头在 `firmware/include/`、测试在 `firmware/tests/`”的分层。

### 13.3 M2-1A 验收清单（公共接口、数据结构、静态实例池、最小堆和基础测试）

**A. 接口契约（`firmware/include/scheduler.h`）**
- [ ] 文件存在且与 `docs/接口规范.md §4` **v0.4** 声明逐项一致：`sched_policy_t`、`ads_task_param_t`、`ads_params_t`、`load_stats_t`、`sched_event_sink_t`、`scheduler_t`、`scheduler_ops_t`（7 个回调）、`scheduler_create/destroy/get_ops/collect_stats/get_effective_param/set_event_sink`。
- [ ] 仅 `#include` 标准头 + `thermo_owl.h` + `task.h`；不出现 OSAL、平台 API、`ads/` 私有头、`runtime/` 头（依赖方向检查）。
- [ ] 所有默认值与合法范围（`ads_params_t`）与 §5.2 表一致；`recover_miss_th_pm` 默认 20 且可配置；`budget_min_ms`/`period_max_ms` 在注释中标注“默认 `0`（Q1 已确认：正式默认，不启用预算下限/周期上限约束；不得引入其他默认数值）”；字段命名与单位后缀（`_pct`/`_pm`）一致。
- [ ] 注释明确：调用顺序、单线程非线程安全、同步事件交付契约（§4.3：恰好一次、`sink==NULL` 视为未订阅且不补发、事件指针仅回调期有效、禁止回调内调用任何调度器公共接口/策略回调、禁止阻塞/IO/动态分配）、`on_feedback` 后窗口计数清零、`PREEMPT` 仅逻辑抢占、统计口径引用 §5.5。
- [ ] 不新增错误码、不扩展 `task_state_t`/`task_desc_t`/`exec_log_t`；`SCHED_MAX_TASKS`/`SCHED_MAX_INSTANCES` 与接口规范一致，并在注释中注明 Q2 已确认口径（单实例 ≤ 2048 B、`SCHED_MAX_INSTANCES=4`、四实例合计 ≤ 8192 B，§7.1/§7.2）。

**B. 核心公共函数与实例池（`sched_core.c`）**
- [ ] `scheduler_create`：四种合法策略返回实例；非法值或实例池耗尽返回 `NULL`；不动态分配；实例池为静态数组。
- [ ] `scheduler_destroy`：`NULL` 安全；实例回收后可被再次 `create`；清除该实例状态与 sink。
- [ ] `scheduler_get_ops`：策略正确映射；`NULL` 返回 `NULL`。
- [ ] `scheduler_collect_stats`：未知 `task_id`/空指针/未初始化分别返回约定错误（`OWL_ERR_PARAM`/`OWL_ERR_STATE`）；字段与 §5.4/§5.5 口径一致（`miss_jobs` 包含 dropped+overrun 等）；`on_feedback` 后窗口累计清零、`window_ms` 更新；`context_switches` 为自 `init` 起累计。
- [ ] `scheduler_get_effective_param`：`init` 后等于初始参数；反馈后反映压缩/恢复值；未知任务返回 `OWL_ERR_PARAM`，未初始化返回 `OWL_ERR_STATE`。
- [ ] `scheduler_set_event_sink`：设置/清除 sink；`sink==NULL` 取消订阅返回 `OWL_OK` 且不补发；sink 非空时每个事件同步恰好调用一次（测试用按值拷贝后计数验证）。
- [ ] `init` 公共校验：`n`、`tasks`、`task_id`、重复 ID、`period_ms`、`deadline_ms`、`budget_ms`、`priority`、`criticality`、§5.2 所有字段合法范围、`budget_min_ms`/`period_max_ms` 约束（§7.3）任一非法返回 `OWL_ERR_PARAM`，失败不部分初始化；重复 `init`/未 `init` 即调用返回 `OWL_ERR_STATE`；`deinit` 后可重新 `init`。
- [ ] 错误码只使用既有 `OWL_OK`/`OWL_ERR_PARAM`/`OWL_ERR_STATE`，**未新增错误码**。
- [ ] 核心公共函数安全处理 `NULL`、未初始化、未知 `task_id`、终态作业（返回错误或安全忽略，不崩溃、不越界、不改统计）；事件回调内重入/调用公共接口属禁止行为（契约注记+防御用例说明核心不做递归保护）。

**C. 内部数据结构与最小堆（`ads_types.h`、`sched_internal.h`、`sched_heap.c`）**
- [ ] `sched_internal.h` 字段覆盖 §7 清单（`cfg`、`initial[]`/`effective[]`、`suppressed[]`、`jobs[]`、堆、`last_running_task`、`next_job_id`、窗口/累计统计、sink、`strategy_cmp` 等）；无 `malloc/calloc/realloc/free`（源码与链接符号检查）。
- [ ] 最小堆插入/删除/调整/定位在 `SCHED_MAX_TASKS` 边界（0、1、满）正确；`heap_pos` 与 `heap` 一致；并列按键确定性（`release_ms↑ → job_id↑` 等）；随机操作对拍测试通过；测试可用测试专用比较键，策略比较键在 1B/1C 接入并回归。
- [ ] C11 `_Static_assert`：按 §7.2 落地两条断言（`sizeof(sched_impl_t) <= SCHED_IMPL_MAX_BYTES`（2048 B）与 `sizeof(sched_impl_t) * SCHED_MAX_INSTANCES <= SCHED_METADATA_BUDGET_BYTES`（8192 B））；测试/验收记录中**实际输出** `sizeof(sched_impl_t)`、`sizeof(sched_impl_t) * SCHED_MAX_INSTANCES` 与断言结果，注明编译器与目标架构；若超限必须报告具体字段、类型、偏移与大小（含对齐分析），不得绕过静态断言或擅自降低 `SCHED_MAX_INSTANCES`（固定 4）或 `SCHED_MAX_TASKS`，由项目负责人决定处置方案，不得只写“满足”。
- [ ] 新增 `firmware/tests/test_scheduler.c` 基础测试可独立编译运行、风格与现有 `firmware/tests` 一致、输出通过/失败汇总；覆盖 A/B/C 各项及事件交付契约基础用例（同步恰好一次、`NULL` 不补发、回调内按值拷贝计数）。

### 13.4 M2-1B 验收清单（FIFO、固定优先级、EDF 策略及测试）

**D. 三策略语义（`sched_fifo.c`、`sched_fp.c`、`sched_edf.c`）**
- [ ] FIFO：按 `release_ms↑ → job_id↑` 取作业；同刻释放次序稳定。
- [ ] FP：按 `priority↓ → release_ms↑ → job_id↑`；`priority` 越大越优先；同优先级并列规则稳定。
- [ ] EDF：按 `deadline_ms↑ → criticality↓ → priority↓ → release_ms↑ → job_id↑` 取作业。
- [ ] 三策略均复用核心公共逻辑（作业槽、堆、统计、事件、过期清理），策略文件只提供排序比较与操作表，不重复实现统计/状态机。
- [ ] 三策略一致的过期清理：`pick_next` 中 `now >= deadline` 且未终态 → `DROPPED`，`miss_jobs+1`、`dropped_jobs+1`，发 `MISS`。
- [ ] 逻辑 `PREEMPT`：`pick_next` 返回有效 `task_id` 且与 `last_running_task` 不同、被换下作业仍 `RUNNING` 未终态时发 `PREEMPT`，并被换下已终态（如刚完成/OVERrun）时不发 `PREEMPT`；无候选返回 `-1` 不改 `last_running_task`、不发事件、不计切换；`context_switches` 仅有效 `task_id` 与上次不同计 +1。
- [ ] `on_slice_end` 累计达预算 → `OVERRUN`（`miss_jobs+1`、`overrun_jobs+1`、`dropped_jobs` 不变，发 `OVERRUN`）；`on_job_complete` 不覆盖 `DROPPED/OVERRUN`；`completed_jobs` 仅对有效 `DONE` 计。
- [ ] 扩充测试组 T-FIFO/FP/EDF：同刻多释放、优先级/截止期并列打破、过期 MISS、逻辑 PREEMPT 场景、START/PREEMPT 事件顺序、切换计数、统计口径。
- [ ] 覆盖 §13.8 红线：仅新增本阶段授权文件，未改 M1 源码/测试；构建配置修改仅限 Q4 授权范围（本子阶段按需不改构建配置时保持原状，若改则记录文件与验证结果）。

### 13.5 M2-1C 验收清单（ADS 策略、过载反馈、LOW 任务压缩和恢复机制及测试）

**E. ADS 语义（`sched_ads.c`）**
- [ ] 以 EDF 为基座：按 `deadline_ms↑ → criticality↓ → priority↓ → release_ms↑ → job_id↑` 排序；未过载时与 EDF 选择结果/作业序列一致（有对照测试）。
- [ ] `on_release`：同任务旧 READY/RUNNING 作业转 `DROPPED`，计 `miss_jobs+1`、`dropped_jobs+1`，旧作业发 `MISS`（新作业先发 `RELEASE`）；积压上限 1。
- [ ] 抑制/准入拒绝：抑制期间新 LOW 作业转 `DROPPED`（准入拒绝），计 `miss_jobs+1`、`dropped_jobs+1`，发 `RELEASE` 后发 `MISS`；HIGH/MID 不被拒绝。
- [ ] `on_slice_end` 累计达预算 → `OVERRUN`（计 `miss_jobs+1`、`overrun_jobs+1`，`dropped_jobs` 不变，发 `OVERRUN`）；`pick_next` 过期清理 `MISS` 计 `miss_jobs+1`、`dropped_jobs+1`；`on_job_complete` 不覆盖 `DROPPED/OVERRUN`，终态重复回调不改计数（§5.5）。
- [ ] `on_feedback` 过载判定：`utilization_pm > 1000` 或 `miss_rate_pm > miss_th_pm` 或 `ready_q_len > queue_th`；过载动作仅对 `CRIT_LOW`：预算压缩 `B_new = max(B_floor, floor(B*alpha_pct/100))`、周期放大 `P_new = min(P_ceil, floor(P*beta_pct/100))`，并保证 `B_new ≤ P_new`；使 `Σ(B_eff/P_eff) > 1` 时停止本窗口后续压缩（整数公式见 §5.2）；对全部 LOW 置 `suppressed=true`；HIGH/MID 有效参数经 `scheduler_get_effective_param` 验证不变。
- [ ] 恢复：连续 `recover_windows`（默认 3）个窗口**同时**满足 `utilization_pm < recover_th_pm`（默认 800）且 `miss_rate_pm < recover_miss_th_pm`（默认 20，可配置），任一不满足则连续计数清零；进入恢复态后每窗口按 priority 升序一步回补：预算 `ceil(B*recover_step_pct/100)` 且不超过初始值（若 `B<B0` 且结果 `≤B` 取 `min(B0,B+1)`），周期 `ceil(P*100/recover_step_pct)` 且不低于初始值（若 `P>P0` 且结果 `≥P` 取 `max(P0,P-1)`），并保证 `B_new ≤ P_new`；若回补使 `utilization_pm > 1000` 停止本窗口后续恢复；恢复态清除 `suppressed`；回补到初始值且条件持续时清除该任务恢复态。2 个连续窗口不恢复。
- [ ] 溢出保护：所有比例/预算/周期运算以 `uint64_t` 为中间量后饱和截断回目标类型；`B` 下限 1；`deadline = release + D` 饱和到 `UINT32_MAX`（§5.2）；测试覆盖接近 `UINT32_MAX` 的大数用例，结果不回绕。
- [ ] 帧合并（刷新类任务丢弃中间帧）**不在第一批实现**，1C 测试不得假设；抑制仅做准入拒绝。
- [ ] 新增测试组 T-ADS-OVERLOAD（构造 `U>1`、`miss>0.05`、`q_len>8` 触发压缩；HIGH 不变；`ΣB/P≤1`；抑制准入拒绝）、T-ADS-RECOVER（连续 3 窗口低载恢复封顶初始；2 窗口不恢复；断窗清零；ceil/至少 +1/-1；清除 suppressed）、T-ADS-OVERFLOW（积压/准入拒绝计 miss+dropped；OVERRUN 计 miss+overrun 后 complete 不覆盖；大数饱和）、T-STATS/SINK（§5.5 六情形统计表、事件顺序、sink 契约）。
- [ ] **Q1 已确认记录**：`budget_min_ms`/`period_max_ms` 正式默认值已由项目负责人确认为 `0`（§18.2，2026-12-28），已写入本文档 §5.2 与接口规范 §4；`0` 为正式默认语义（不启用下限/上限约束），不再是临时占位，`cfg==NULL` 使用默认 0 适用于 1A/1B/1C 全部测试；M2-1C 无参数确认阻塞，不得编造其他默认数值。

### 13.6 M2-1D 验收清单（完整边界测试、M1 兼容性回归和正式验收）

**F. 边界与防御测试补全（`test_scheduler.c`）**
- [ ] 覆盖 §13.3–§13.5 全部条款，补齐边界：任务数 0/超限（`> SCHED_MAX_TASKS`）、重复 `task_id`、`task_id` 越界（0、`TASK_ID_COUNT+1`）、`period_ms=0`、`budget_ms=0`、`budget>period`、`deadline=0`、`deadline>period`、`priority` 越界（<0、>31）、非法 `criticality`、`quantum_ms=0`、`feedback_window_ms=0`、`alpha_pct=0/100` 边界、`recover_windows=0`、`budget_min_ms>B0`、`period_max_ms<P0`、窗口边界恰好命中、久无作业、满堆积压、同刻多任务释放、同任务连续覆盖、恢复中预算/周期到达初始边界、`on_slice_end(slice_ms=0)`、终态重复回调、公共函数回调重入（验证契约说明的行为）、满实例池后顺序复用覆盖四策略。
- [ ] 覆盖事件交付契约（§4.3）：六类事件均能产生且非空 sink 时各恰好一次；RELEASE→MISS 顺序（被拒新作业先 RELEASE，旧作业 MISS 在 RELEASE 后）；`pick_next` 内 MISS→PREEMPT→START 顺序；`sink==NULL` 不回调且重新设置后不补发；回调内仅按值拷贝 `exec_log_t` 到自有缓冲（不保存指针、不调用公共接口）。
- [ ] 静态断言与 `sizeof` 实测记录：按 Q2 已确认口径（单实例 ≤ 2048 B、4 实例合计 ≤ 8192 B）落实两条断言并记录实际输出（`sizeof(sched_impl_t)`、`sizeof(sched_impl_t) * SCHED_MAX_INSTANCES`、编译器/目标架构）；若实际结构超限，必须报告具体字段、类型、偏移与大小（含对齐分析），不得绕过静态断言或擅自降低 `SCHED_MAX_INSTANCES`（固定 4）或 `SCHED_MAX_TASKS`，由项目负责人决定处置方案，并同步文档。

**G. M1 兼容性回归与构建接入**
- [ ] 既有 `test_osal`、`test_task_manager`、`test_task_runtime` 全部通过且输出与改动前一致；M1 目录（`firmware/runtime/`、`firmware/platform/`、`firmware/include/` 既有文件、`firmware/tests/` 既有测试）**零改动**（文件哈希/diff 核对）。
- [ ] 构建接入按 **Q4 已确认授权**执行：仅新增 ADS 源文件编译配置、新增 `test_scheduler` 目标并接入现有构建/测试流程，保留原有 M1 构建目标/测试目标与执行语义；禁止修改 M1 Runtime 源码、原有 M1 测试逻辑与将 ADS 接入 M1 Runtime；记录修改的文件（`CMakeLists.txt`、scripts 中必要的 Windows 构建脚本）与构建/测试输出。
- [ ] 如本环境构建工具缺失（如 cmake/make 未安装），须在该机器以实际可用的编译方式验证并如实记录“已编译验证 / 仅静态审查”的区别，不得虚报通过。

**H. 第一批正式验收与交付物**
- [ ] 产出第一批验收记录（按子阶段分节）：各子阶段编译命令、测试输出、M1 回归输出、无动态分配与无新增错误码核对、`sizeof` 实测与静态断言输出、事件交付契约用例结果、统计口径用例结果。
- [ ] **红线确认（§13.8）**：未创建 `sched_exec.*`、`firmware/ads/sim/`、JSON 解析、实验脚本与分析报告；未改 M1 源码/测试；构建配置仅在 Q4 授权范围内修改（新增 ADS 编译配置与 `test_scheduler` 目标、接入现有构建/测试流程，保留 M1 原目标/测试/执行语义，修改文件已在验收记录列出）；未扩展 `task_state_t`、`task_desc_t`、`exec_log_t`；未实现帧合并。
- [ ] 正式验收通过后停止编码，提交验收结论与修改清单，等待项目负责人确认是否进入 M2 第二批。

### 13.7 第一批测试用例分组与子阶段映射

| 组 | 用例示例 | 子阶段 | 对应条款 |
|---|---|---|---|
| T-CORE | create 四策略/非法策略/池耗尽；destroy 幂等；get_ops 映射；满池与顺序复用 | 1A | A、B |
| T-PARAM | 默认参数与合法范围；非法 `n`/`period`/`budget`/`deadline`/`priority`/`criticality`/重复 id/`quantum=0`/`recover_windows=0`/`budget_min_ms`/`period_max_ms` 约束 | 1A（1C 补参数边界） | A、B、E |
| T-HEAP | 插入≤16、弹出顺序、定位更新、边界 0/1/16 对拍、确定性并列 | 1A | C |
| T-FIFO/FP/EDF | 同刻多释放、优先级/截止期并列打破、过期 MISS、逻辑 PREEMPT、切换计数 | 1B | D |
| T-ADS-OVERLOAD | 构造 `U>1`、`miss>0.05`、`q_len>8` 触发压缩；HIGH 不变；`ΣB/P≤1`；抑制准入拒绝计 miss+dropped | 1C | E |
| T-ADS-RECOVER | 连续 3 窗口低载逐步恢复封顶初始；2 窗口不恢复；断窗清零；ceil/至少 +1/-1；清除 suppressed | 1C | E |
| T-ADS-OVERFLOW | 积压丢弃/准入拒绝记 miss+dropped；OVERRUN 计 miss+overrun 后 complete 不覆盖；大数饱和 | 1C | E |
| T-STATS/SINK | §5.5 六情形统计表；collect 后清零；六类事件序列与顺序；sink NULL 不补发；回调值拷贝 | 1A 基础、1B/1C 策略事件、1D 完整 | B、D、E、F |
| T-DEFENSIVE | 空指针/未初始化/未知 task/终态作业/重复 init/重入约定/满池/边界参数 | 1A 基础、1D 补全 | B、F |
| T-ACCEPT | M1 回归、静态断言与 `sizeof` 实测、无动态分配符号检查、红线核对 | 1D | G、H |

### 13.8 第一批红线（所有子阶段均适用）

- **只新增，不改既有（Q4 授权例外）**：除 `firmware/include/scheduler.h`、`firmware/ads/*`、`firmware/tests/test_scheduler.c` 外，不修改任何 M1 源码、头文件与测试；**唯一例外为 Q4 授权范围内的构建配置**——`CMakeLists.txt` 与必要的 Windows 构建脚本仅可新增 ADS 编译配置、新增 `test_scheduler` 目标并接入现有构建/测试流程，必须保留 M1 原有构建目标/测试目标/执行语义，禁止修改 M1 Runtime 源码或既有测试逻辑。
- **不做后续批次内容**：不创建 `sched_exec.*`、`firmware/ads/sim/` 及 JSON 解析、实验脚本/分析/报告；不实现帧合并、真实执行层与仿真器 CLI。
- **不扩展 M1 契约**：不扩展 `task_state_t`、`task_desc_t`、`exec_log_t` 字段，不新增错误码。
- **无动态内存**：核心与策略代码不使用 `malloc/calloc/realloc/free`。
- **参数不编造**：`budget_min_ms`/`period_max_ms` 已确认为默认 `0`（Q1 已确认，正式默认语义，不得引入其他默认数值）；S1/S3/S4 参数不补全；“`recover_miss_th_pm` 默认 20 可配置”为定稿。
- **如实记录**：环境不支持真实编译/运行时须明确区分“已验证/仅静态审查”，不得虚报；本次文档修订本身不编译、不测试（无 C/H 源码变更）。

## 14. M2 第二批详细范围与验收（真实执行层）

> 前提：第一批验收通过（核心纯逻辑与接口冻结）。本批**只做**真实执行层，不实现仿真器 CLI、JSON 配置加载、实验脚本/报告，不改 M1 任何文件。

### 14.1 范围与建议文件

```
firmware/runtime/sched_exec.h        # 执行层对外接口（初始化/启动/停止/去初始化/可选配置）
firmware/runtime/sched_exec.c        # 独立执行线程、释放调度、分片计量、窗口反馈、事件输出
firmware/tests/test_sched_exec.c     # 集成测试（可选入口注入，短时运行）
```

- **作业参数表**：接收 ADS 自有静态配置表（`ads_task_param_t[]`）；测试可通过入口注入或短周期任务集缩短运行时间。
- **任务入口**：经 `task_config_get(task_id_t)` 取得 `task_desc_t` 的 `entry/arg/stack_bytes`；M1 阶段为占位入口，不要求业务逻辑。
- **可选观测**：`task_sched_ops_t` 观测适配器**不在本批必需交付内**（是否做列入 §18）。
- **线程**：经 OSAL 创建/停止/回收，不调用 `TerminateThread`，不改 `osal_windows.c`。

### 14.2 验收清单

- [ ] `sched_exec` 公开接口语义清晰（init/start/stop/deinit、错误返回），调用顺序与线程安全约定写入头文件注释。
- [ ] 独立执行线程可按配置策略（至少 EDF 与 ADS 两组）运行；`SchedulerTask` 不充当执行载体（无相关改动）。
- [ ] 释放、执行、`on_slice_end`（以墙钟耗时计量）、`on_job_complete`、窗口 `collect_stats` + `on_feedback` 全链路打通；事件 sink 能收到 `RELEASE/START/COMPLETE/MISS/OVERRUN` 序列（按 §4.3 同步恰好一次契约；**真实层永不产生 `PREEMPT`，必须在测试与验收记录中注明**；作业间切换只体现 `START` 与 `context_switches`）。
- [ ] 真实层“整函数不可抢占”行为如实体现：`exec_ms > quantum_ms` 时只在函数返回后产生一次分片记录；预算耗尽标记 `OVERRUN` 且不被 `complete` 覆盖；统计符合 §5.5（OVERRUN 计 `miss+overrun` 不计 dropped）。
- [ ] `stop` 在作业之间响应，线程正常 join；无残留线程、无崩溃、无 `TerminateThread`。
- [ ] 执行层可被去初始化后重新初始化；异常配置（策略非法、任务数非法、入口缺失）返回错误且不创建线程。
- [ ] **M1 兼容性回归**：既有测试全部通过；M1 既有文件（`task_manager.*`、`task_runtime.*`、`task_config.*`、`task.h`、`osal_*`、`main_windows.c`、既有测试）零改动；构建配置修改仅限 Q4 已确认的有限授权原则（第一批授权：新增 ADS 源文件编译配置与 `test_scheduler` 目标、接入现有构建/测试流程、保留 M1 原目标/测试/执行语义，见 §18.2）；本批新增 `sched_exec`/`test_sched_exec` 目标与链接如需修改 `CMakeLists.txt` 或 Windows 构建脚本，沿用同一有限授权原则（仅新增目标/链接、不改 M1 原目标与既有测试逻辑、保留原执行语义），并在验收记录中列出修改文件；若需超出该范围须先向项目负责人确认。
- [ ] 本批未创建 `firmware/ads/sim/`、未写 JSON 解析、未写实验脚本与分析/报告。
- [ ] 产出第二批验收记录：运行命令、真实运行日志摘要、测试输出、“整函数不可抢占”限制说明、M1 零改动核对。

### 14.3 明确不做与限制

- 不在真实层比较/调优策略参数（D3）；真实路径结果仅作集成验证，不与仿真数值直接对比排名。
- 不宣称毫秒级抢占或高精度定时；Windows 唤醒抖动归入 R2。
- 不修改 `task_desc_t` 加 `budget_ms`，不修改 `task_state_t`。

## 15. M2 第三批详细范围与验收（离散事件仿真器 + 实验流水线）

> 前提：第一批核心冻结；第二名第二批执行层可并行或在其后。本批交付算法对比主依据（D3/D9）。

### 15.1 范围与建议文件

```
firmware/ads/sim/sim_core.h/.c       # 虚拟时钟、事件队列、运行循环，复用 scheduler_ops_t
firmware/ads/sim/sim_main.c          # 命令行入口：场景/策略/seed/时长/输出路径
firmware/tests/test_sim.c            # 仿真器确定性/事件语义测试（可选同风格）
scripts/run_experiments.bat          # 按场景×策略×seed 批量运行并汇总（参数待核对后生成）
experiments/analyze.py               # 读取 CSV 计算指标表
experiments/reports/调度实验报告.md   # 结果报告（由实际运行数据生成）
```

- **配置**：S2 可直接用 `experiments/configs/task_set_s2_medium.json`（参数缺口见 §16）；S1/S3/S4 配置文件在参数核对确认后补齐；配置读取实现方式（最小 JSON 子集 vs C 静态表）第三批前评审（§18）。
- **共享核心**：四策略全部经 `scheduler_create` 取得；仿真器不得内嵌任何策略判断。
- **输出**：按 `docs/调度实验方案.md §5.1` 输出 `experiments/results/{scenario}_{policy}_seed{seed}.csv`；字段与顺序固定。
- **分析与报告**：指标口径按实验方案 §6/§7；报告中的数值只来自实际 CSV 计算结果，未运行不得填数。

### 15.2 验收清单

- [ ] 仿真器为单线程、虚拟时钟、事件驱动、无 OSAL/线程/墙钟/动态分配依赖；核心复用 `scheduler_ops_t`。
- [ ] 事件循环与 §9.2、实验方案 §5 一致：同刻释放顺序 `(release_ms, task_id)`；`delta = min(quantum, budget_left, 下一事件-t, duration-t)` 正确；分片/完成/释放/窗口边界处理正确；分片到期/重选其他作业时按 §5.6 产生**逻辑 `PREEMPT`**（被换下作业仍 `RUNNING` 时），同任务继续或已终态不产生。
- [ ] 四组策略（A FIFO、B FP、C EDF、D ADS）均可运行；S2 全组跑通并产出 4 份（含 seed）CSV。
- [ ] **确定性**：同配置、同 seed 两次运行 CSV 逐字节一致；不同 seed 仅影响抖动取值，不影响事件语义。
- [ ] **核心一致性**：同一组输入下，仿真产生的事件序列（RELEASE/START/PREEMPT/COMPLETE/MISS/OVERRUN 及作业 ID/时刻）与用同一核心手工驱动的参考序列一致；ADS 在未过载时选作业与 EDF 一致（对照断言）；统计口径与 §5.5 一致。
- [ ] 指标计算正确：miss 率（含 DROPPED 与 OVERRUN）、平均/最大响应时间、平均等待、超预算率、上下文切换次数、CPU 利用率、HIGH 任务 miss 率，均有单元测试或手算样例核对；CSV 中 OVERRUN 作业 `missed=1, overrun=1`，DROPPED 作业 `missed=1, overrun=0`。
- [ ] `scripts/run_experiments.bat` 一键重跑全场景；`py -m experiments.analyze` 能生成指标表；报告包含实验环境、配置、seed、指标对比、结论与限制（含整函数不可抢占/D2 的说明）。
- [ ] **数据红线（D9）**：S1/S3/S4 参数未确认时不得编造场景数值；如仅 S2 可运行，报告须明确标注其余场景“待参数确认，暂无数据”。
- [ ] **M1 兼容性回归**：既有测试全部通过；M1 既有源码/测试零改动；第一批核心与第二批执行层回归通过。
- [ ] 产出第三批验收记录：命令、CSV 样例、指标表、报告文件、确定性比对记录、M1 零改动核对。

## 16. S2 配置参数核对（已有 / 缺失）

> 核对对象：`experiments/configs/task_set_s2_medium.json`（只读检查，未修改）。
> 核对基准：`firmware/runtime/task_config.c`、`docs/多线程框架设计.md §3`、`docs/ADS调度算法设计.md §6/§8`、`docs/调度实验方案.md §3/§4`。
> 原则（D9）：只记录核对事实；**S1/S3/S4 具体数值未核对前不得补全**。

### 16.1 全局字段（已有）

| JSON 字段 | 值 | 核对结论 |
|---|---|---|
| `name` | `s2_medium_load` | 实验标识名（小写），不是任务名；与场景 S2 对应，不构成与任务名的差异 |
| `duration_ms` | `60000` | 实验时长，已有 |
| `quantum_ms` | `1` | 与 ADS 设计 §8、实验方案 §4 一致 |
| `feedback_window_ms` | `200` | 与 ADS 设计 §8、实验方案 §4 一致 |
| `seed` | `2026` | 随机种子，已有 |

### 16.2 任务集（已有，9 项）

| task_id | name | period_ms | deadline_ms | budget_ms | prio | criticality |
|---|---|---|---|---|---|---|
| 1 | sensor | 100 | 100 | 20 | 24 | high |
| 2 | algorithm | 200 | 200 | 30 | 26 | high |
| 3 | gimbal | 100 | 100 | 10 | 22 | mid |
| 4 | oled | 200 | 200 | 20 | 18 | mid |
| 5 | tft | 500 | 500 | 40 | 14 | low |
| 6 | input | 100 | 100 | 6 | 20 | mid |
| 7 | network | 1000 | 1000 | 30 | 16 | mid |
| 8 | scheduler | 50 | 50 | 6 | 30 | high |
| 9 | monitor | 1000 | 1000 | 10 | 8 | low |

核对结论：
- `period_ms`、`deadline_ms`（均为隐含 D=P）、`priority`、`criticality` 与 `task_config.c` 及 `多线程框架设计 §3` **完全一致**。
- `budget_ms` 与 `多线程框架设计 §3` 的 `B` 列 **完全一致**（ADS 参数不进入 `task_desc_t`）。
- `task_id` 与 `task_id_t` 一致（`Input=6`、`Network=7` 未对调）。
- **带宽和核对**：`20/100 + 30/200 + 10/100 + 20/200 + 40/500 + 6/100 + 30/1000 + 6/50 + 10/1000 = 0.20+0.15+0.10+0.10+0.08+0.06+0.03+0.12+0.01 = 0.85`，与 S2 场景“中载 ≈ 0.85”一致。
- JSON 不含 `stack_bytes`/`entry`（属运行层配置，由 `task_config.c` 提供），此差异正常。

### 16.3 缺失参数（运行仿真/反馈前必须补齐或明确默认）

| 缺失项 | 文档出处/建议默认 | 状态 |
|---|---|---|
| `alpha_pct`（预算压缩系数，默认 70 = 0.70） | ADS 设计 §6/§8 | JSON 未配置 → 使用 §5.2 默认值；是否入场景 JSON 后续决定 |
| `beta_pct`（周期放大系数，默认 150 = 1.50） | ADS 设计 §6/§8 | 同上 |
| `miss_th_pm`（默认 50 = 0.05） | ADS 设计 §6/§8 | 同上 |
| `recover_th_pm`（默认 800 = 0.80） | ADS 设计 §6/§8 | 同上 |
| `queue_th`（默认 8） | ADS 设计 §8 | 同上 |
| `recover_windows`（默认 3） | ADS 设计 §6；已入 `ads_params_t`（§5.2） | 同上 |
| `recover_step_pct`（默认 110 = 1.10） | ADS 设计 §6；已入 `ads_params_t`（§5.2） | 同上 |
| `recover_miss_th_pm`（默认 20 = 0.02） | ADS 设计 §6 控制律；**本次审查定稿为可配置参数**（§5.2） | JSON 未配置时用默认 20 |
| `budget_min_ms`（`B_min`，压缩预算下限） | ADS 设计 §6 提及；**Q1 已确认默认 0** | 正式默认 `0` = 不启用预算下限约束（非临时占位，Q1 已确认）；合法范围 0 或 `1..min_i(B0_i)`，非零值按合法范围校验；不得编造其他默认数值 |
| `period_max_ms`（`P_max`，放大周期上限） | ADS 设计 §6 提及；**Q1 已确认默认 0** | 正式默认 `0` = 不启用周期上限约束（非临时占位，Q1 已确认）；合法范围 0 或 `max_i(P0_i)..UINT32_MAX`，非零值按合法范围校验；不得编造其他默认数值 |
| 执行时间抖动模型（`[0.6B, 1.0B]` 的分布/取值方式/开关） | 实验方案 §4 | 仅给范围，分布与参数未定（§18 Q7） |
| 释放相位 / 首次释放偏移 | 文档未定 | 待确认（§18 Q8；默认全部从 0 释放会造成同刻集中） |
| S4 两段切换时刻与参数 | 实验方案 §3（前 50% 0.6，后 50% 1.1） | 仅场景描述，无配置（§18 Q9） |
| S1 / S3 / S4 任务集配置 | 实验方案 §3 | **文件不存在**，仅有目标利用率描述；未核对前不补全（§18 Q9） |
| 抑制持续时间与帧合并的量化细节 | ADS 设计 §6 | 抑制与恢复规则已按 §6.3 定稿（恢复态清除 `suppressed`）；帧合并涉及业务标识，**M2 第一批不实现**（§18 Q10） |

### 16.4 参数核对结论

- S2 任务集本身的周期/截止/预算/优先级/关键度与设计文档一致，可直接作为第一批纯逻辑测试（C 构造配置）与第三批 S2 仿真的输入依据。
- JSON 缺少全部 ADS 反馈可调参数（除 `quantum_ms`、`feedback_window_ms` 外）：`recover_miss_th_pm` 已定稿默认 20、可配置；其余在未配置时使用 §5.2 默认值（`alpha_pct=70`、`beta_pct=150`、`miss_th_pm=50`、`recover_th_pm=800`、`queue_th=8`、`recover_windows=3`、`recover_step_pct=110`）；`budget_min_ms`/`period_max_ms` 的正式默认值已由项目负责人确认为 `0`（Q1 已确认，0 = 不启用预算下限/周期上限约束，正式默认语义），JSON 未配置时使用 0，不得编造其他默认数值；仿真按默认 0 运行无需再标注“未确认占位默认值”。
- S1/S3/S4 配置文件不存在，参数需逐项核对后再生成；不得按目标利用率倒推编造。
- 核对结论已同步引用至 `docs/调度实验方案.md §10` 与 §5.1 注记。

## 17. 修改清单与未改声明（v1.1 编码前审查 + v1.2 项目负责人确认）

### 17.1 v1.1 编码前最终审查修改的文档（历史记录）

| 文件 | 修改内容 |
|---|---|
| `docs/M2_ADS技术架构设计.md` | v1.0→v1.1：头部“v1.1 定稿关键规则”总表；§1.1 M2 里程碑行改为 M2-1A/1B/1C/1D 子阶段；§1.3 冲突修正对照表引用同步；§3 旧引用修正；§4.3 事件交付契约重写；§4.4/§6 接口规范版本引用 v0.2→v0.3；§5.2 参数合法范围、`recover_miss_th_pm` 可配置、`budget_min_ms`/`period_max_ms` 待确认阻塞项、压缩/恢复整数公式与溢出保护；§5.4 统计口径；新增 §5.5 作业统计语义表、§5.6 事件复用与 PREEMPT 语义；§6.3 策略操作表与 ADS 反馈细则重写；新增 §7.1 容量核算与静态断言、§7.2 实施期静态断言与实测要求、§7.3 参数与数据校验补充；§8.3 真实层统计/事件补充与新增 §8.3a；§9.2 仿真逻辑 PREEMPT 与同刻顺序；§10 抢占点与口径说明；§11 口径引用；§12 R6 更新、新增 R13/R14；§13 重写为 M2-1A/M2-1B/M2-1C/M2-1D 验收清单、测试分组映射与红线（§13.2 建议文件结构图中 `sched_fixed_prio.c` 更正为 `sched_fp.c`）；§14.2/§15.2 验收同步；§16.3/§16.4 参数核对更新；§17/§18 更新；结尾版本改 v1.1 |
| `docs/接口规范.md` | 版本头 v0.2→v0.3；§4 调度声明补充合法范围注释、`recover_miss_th_pm` 可配置、`budget_min_ms`/`period_max_ms` 待确认、事件交付契约、`load_stats_t` 统计口径、`PREEMPT` 仅逻辑抢占、容量口径注记、策略文件名统一为 `sched_fp.c`、六类事件第一批全部支持；§12 增加 v0.3 版本记录；§13 `scheduler.h` 行改为 M2-1A 并注明第一批子阶段 |
| `docs/ADS调度算法设计.md` | §3.1/§3.2/§3.3/§3.5 统计口径（OVERRUN 计 miss+overrun 不计 dropped；积压丢弃与准入拒绝计 miss+dropped）与恢复/抑制定稿；§4 伪代码注记；§6 控制律与参数公式；§8 参数表补全（`recover_miss_th`/K/step/待确认 B_min/P_max）；§9 落地情况按 M2-1A/1B/1C/1D 更新 |
| `docs/调度实验方案.md` | 开头口径说明；§4 配置注记（抖动待确认、默认参数、统计与 CSV 口径）；§5 事件语义；§5.1 CSV `missed`/`overrun` 约定与逻辑 PREEMPT 注；§6 指标口径（miss 含 DROPPED+OVERRUN、统计口径补充）；§10 落地表按子阶段更新与里程碑口径注 |
| `docs/项目总体设计.md` | §4 抽象接口行注 M2-1A；§5 调度算法行第一批子阶段；§6.1 “调度器元数据 ≤ 2 KB”口径待确认注与估算；§6.2 静态断言与实例池约束；§8 里程碑 M2 第一批子阶段 1A–1D；结尾注补充子阶段与待确认阻塞项 |
| `docs/多线程框架设计.md` | §9 落地情况中 M2 第一批细化为 M2-1A/1B/1C/1D（与 M2 文档口径一致），里程碑口径注补充子阶段与容量口径待确认 |

### 17.2 v1.2 项目负责人确认 Q1/Q2/Q4 后修改的文档（2026-12-28）

| 文件 | 修改内容 |
|---|---|
| `docs/M2_ADS技术架构设计.md` | v1.1→v1.2：头部版本与关键规则总表更新 Q1/Q2/Q4；§1.1 M2 里程碑行；§4.4 接口规范版本引用 v0.3→v0.4；§5.2 参数默认值改为 0（Q1 已确认）并说明正式默认语义；§6.3 `init` 边界同步；§7/§7.1/§7.2/§7.3 容量口径改为 Q2 已确认（单实例 ≤ 2048 B、`SCHED_MAX_INSTANCES=4`、四实例合计 ≤ 8192 B；静态断言与 `sizeof` 实测；超限报告字段大小、不得绕过或降实例数）；§12 风险 R6/R9/R10 更新并新增 R15（Q4 构建授权风险）；§13 引言、§13.1、§13.2、§13.3–13.6 验收清单、§13.8 红线同步 Q1/Q2/Q4 与接口规范 v0.4；§14.2 M1 回归与构建接入同步 Q4；§16.3/§16.4 参数核对结论更新；§17/§18 更新（Q1/Q2/Q4 移入 §18.2 已确认记录，§18.1 仅保留 Q3、Q5–Q12）；文末版本 v1.2。 |
| `docs/接口规范.md` | 版本头 v0.3→v0.4；§4 状态引用 v1.1→v1.2、`SCHED_MAX_INSTANCES` 注释与 `budget_min_ms`/`period_max_ms` 默认值注释更新（Q1/Q2）、修订说明与已确认项（Q1/Q2/Q4）；§12 增加 v0.4 版本记录；§13 `scheduler.h` 行与里程碑注同步。**未改任何 M1 接口签名与 §4 函数签名/结构体字段**。 |
| `docs/ADS调度算法设计.md` | 开头与 §9 命名口径版本引用 v1.1→v1.2；§6 参数说明与 §8 参数表将 `budget_min_ms`/`period_max_ms` 改为默认 0（Q1 已确认）；§9 落地情况同步 Q2 容量口径、Q4 构建接入、接口规范 v0.4、M2-1C 无参数阻塞。 |
| `docs/调度实验方案.md` | §4 默认参数注记改为 `budget_min_ms`/`period_max_ms` 正式默认 0（Q1 已确认，不再是占位值）；§10 落地表同步 M2-1A 构建接入与 1C 无参数阻塞；里程碑注补充 Q1/Q2/Q4 已确认。 |
| `docs/项目总体设计.md` | §5 调度算法行、§6.1 调度器元数据与合计余量、§6.2 约束落实、§8 里程碑 M2 行与结尾注更新为 Q1/Q2/Q4 已确认口径（默认 0；单实例 ≤ 2048 B、4 实例合计 ≤ 8192 B；Q4 有限构建授权）。 |
| `docs/多线程框架设计.md` | §9 落地情况 M2 行与里程碑口径注同步 Q1/Q2/Q4（默认 0、单实例 ≤ 2048 B、4 实例合计 ≤ 8192 B、Q4 构建接入、接口规范 v0.4）。 |

### 17.3 未修改声明（v1.2 确认更新红线）

- **未创建/未修改任何 `.c/.h` 源码**：`firmware/include/scheduler.h` 未创建；`firmware/ads/` 仍仅原有 `.gitkeep`；`firmware/runtime/*`、`firmware/include/*`、`firmware/platform/*`、`firmware/app/*` 均未改动。
- **未修改构建配置与测试**：`CMakeLists.txt`、`scripts/*`、`firmware/tests/*` 均未改动；未新增任何测试。Q4 授权的构建配置修改属于 M2-1A 实施阶段事项，本次文档更新**未执行任何构建配置修改**。
- **未修改实验配置与结果目录**：`experiments/` 下所有文件未改动。
- **未修改错误码与既有类型**：`thermo_owl.h`、`task.h` 未改动；`task_state_t`、`task_desc_t`、`exec_log_t` 未扩展。
- `docs/第一阶段验收报告.md`、`docs/M1_Runtime开发报告.md` 作为历史记录保持原样。
- `README.md` 本次未修改（非必要修改项）。
- 本次仅修改 `docs/` 下的六份设计文档（M2 技术架构设计、接口规范、ADS 调度算法设计、调度实验方案、项目总体设计、多线程框架设计），未触及源码、脚本、测试与实验配置。
- **未编译、未测试**：本次文档修订无任何 C/H 源码或构建配置变更，且任务要求明确不编译、不测试；所有“验收”表述均为后续实施阶段的验收基线，而非已完成结果。

## 18. 已确认问题与剩余待确认问题

### 18.1 仍待项目负责人确认/决定的问题（按优先级；均不阻塞 M2 第一批编码）

> Q1/Q2/Q4 已由项目负责人确认（2026-12-28），见 §18.2.2；下表仅保留尚未确认的问题，均不阻塞 M2 第一批编码。

| # | 问题 | 影响批次 | 现状/建议 |
|---|---|---|---|
| Q3 | 真实执行层作业入口与预算来源：`task_config_get` 占位入口 + ADS 独立参数表，测试是否允许注入入口覆盖表 | 第二批 | §8.2 已给建议（占位入口 + 可选测试注入）；需确认测试注入接口是否纳入交付 |
| Q5 | `task_sched_ops_t` 观测适配器是否在 M3 实施、是否需要互斥保护 | M3 | D6 定为可选观测；并发回调与非原子设置风险见 R3 |
| Q6 | 仿真器读取配置的方式：最小 JSON 子集解析 vs C 静态配置表 | 第三批 | D8 仅排除第一批；第三批实现前评审，避免引入第三方库 |
| Q7 | 执行时间抖动分布（`[0.6B, 1.0B]` 内均匀还是其他）与是否可关 | 第三批 | 实验方案 §4 仅给范围；需确认分布与随机序列生成方式（跨平台可复现 PRNG） |
| Q8 | 释放相位/首次释放错峰规则（默认是否全部在 0 时刻释放） | 第三批（也影响第一批测试样例） | 全部同刻释放会放大同刻竞争，需确认默认规则 |
| Q9 | S1/S3/S4 任务集具体参数（任务集选取、S4 分段切换时刻与参数） | 第三批 | 未核对前不补全（D9）；需按设计文档与实验方案逐项核对确认 |
| Q10 | 刷新类任务（如 OLED 帧合并）的帧标识与合并归属：核心、执行层还是业务入口 | 第二批/M3 | ADS 设计 §6 提及帧合并但无数据字段；**M2 第一批不实现帧合并**；建议核心仅提供接口位，业务标识由执行层/业务确认 |
| Q11 | `GimbalTask → AlgorithmTask` 依赖是否为最终业务接口 | M3 | 维持 D7“待业务接口确认的初步依赖”，不影响 M2 核心与仿真 |
| Q12 | 真实执行层是否需要在 Windows 上默认接入启动入口（如独立示例程序） | 第二批 | 当前建议仅通过测试/独立入口启动，不改 `main_windows.c` |

> 说明：原 v1.0 列表中的 Q2（`recover_miss_th` 是否可配置）、Q3（准入拒绝是否计 `miss_jobs`）、Q4（积压覆盖是否双计）、Q5（恢复取整规则）、Q6（PREEMPT 产出批次与真实层行为）、Q16（容量是否同时满足）已在本轮定稿，见 §18.2；原 Q7–Q15、Q17 依次重排为现行 Q3–Q12。

### 18.2 已确认的问题（v1.1 审查定稿 + 2026-12-28 项目负责人确认）

#### 18.2.1 v1.1 编码前最终审查已定稿的问题（历史）

| 原编号 | 问题 | 定稿结论 | 依据 |
|---|---|---|---|
| 原 Q2 | `recover_miss_th`（0.02）是否作为可配置参数 | **是**：`ads_params_t.recover_miss_th_pm` 为可配置参数，默认 20（千分比 0.02），合法范围 `0..1000` | §5.2、§6.3 |
| 原 Q3 | ADS 抑制期间准入拒绝的新作业是否计入 `miss_jobs` | **计入**：`miss_jobs+1` 且 `dropped_jobs+1`，事件为先 `RELEASE` 后 `MISS`（`dropped_jobs ⊂ miss_jobs`） | §5.5、§6.3 |
| 原 Q4 | 同任务旧作业被新释放丢弃时 `miss_jobs` 与 `dropped_jobs` 是否双计 | **双计**：`miss_jobs+1` 且 `dropped_jobs+1`（`dropped_jobs ⊂ miss_jobs`），旧作业发 `MISS`、新作业先发 `RELEASE` | §5.5、§6.3 |
| 原 Q5 | 恢复向初始值回补的取整规则 | **预算**：`ceil(B*recover_step_pct/100)` 且不超过初始值；若 `B<B0` 且结果 `≤B` 则取 `min(B0, B+1)`。**周期**：`ceil(P*100/recover_step_pct)` 且不低于初始值；若 `P>P0` 且结果 `≥P` 则取 `max(P0, P-1)`。保证 `B_new ≤ P_new`；`uint64_t` 中间量并饱和截断 | §5.2、§6.3 |
| 原 Q6 | `PREEMPT` 事件的最早产出批次与真实路径是否产生 | **第一批核心实现六类事件全部支持**；`PREEMPT` 仅表示调度层逻辑抢占：仿真路径允许产生（分片让出/重选其他作业且被换下作业仍 `RUNNING`），**真实执行层永不产生**；真实层不宣称可中途抢占 `task_entry` | §5.6、§6.3、§9.2、§10 |
| 原 Q16 | 容量是否同时满足 | 估算单实例约 1.5–1.7 KB，**不能仅凭文档断言**，M2-1A 须落实 C11 静态断言并实测输出 `sizeof`；4 实例合计与 2 KB 总量口径冲突须确认（并入现行 Q2，已于 2026-12-28 确认，见 §18.2.2）；超限按 §7.1 裁剪顺序处理 | §7.1、§7.2 |

#### 18.2.2 项目负责人已确认的问题（Q1/Q2/Q4，2026-12-28）

| 编号 | 问题 | 项目负责人确认结论 | 依据 |
|---|---|---|---|
| **Q1** | `budget_min_ms`（`B_min`）与 `period_max_ms`（`P_max`）的正式默认值与合法范围 | `budget_min_ms` 默认 `0`（不启用预算下限约束）；`period_max_ms` 默认 `0`（不启用周期上限约束）；`0` 是**正式默认语义，不再是临时占位值**；非零值继续按现有合法范围（`1..min_i(B0_i)` / `max_i(P0_i)..UINT32_MAX`）校验；`cfg==NULL` 使用 §5.2 默认参数；不得擅自引入其他默认数值；`init` 时 `budget_min_ms > 0` 且大于任一任务初始预算、或 `period_max_ms > 0` 且小于任一任务初始周期返回 `OWL_ERR_PARAM` | §5.2、§6.3、§16.3/§16.4、接口规范 §4（v0.4） |
| **Q2** | 调度器元数据 2 KB 口径与 `SCHED_MAX_INSTANCES` | 采用**单实例 2 KB 限制**（非整个模块总计 2 KB）：`sizeof(sched_impl_t) <= 2048 Bytes`、`SCHED_MAX_INSTANCES = 4`、四个实例元数据预算合计 `<= 8192 Bytes`；其他模块静态数据、测试数据单独核算，不得混入单实例大小；M2-1A 用 C11 `_Static_assert`（`SCHED_IMPL_MAX_BYTES = 2048u`、`SCHED_METADATA_BUDGET_BYTES = 8192u`）并做 `sizeof` 实测输出；若实际结构超限，必须报告具体字段和大小（含对齐分析），**不允许绕过静态断言或擅自降低实例数量（`SCHED_MAX_INSTANCES` 固定为 4）或 `SCHED_MAX_TASKS`**，由项目负责人决定处置方案 | §7、§7.1、§7.2、§7.3、接口规范 §4（v0.4）、项目总体设计 §6.1/§6.2 |
| **Q4** | 构建接入与脚本修改授权 | 正式授权 M2 第一批为新增 ADS 模块和独立测试目标而修改 `CMakeLists.txt` 与必要的 Windows 构建脚本。授权范围仅限：新增 ADS 源文件编译配置、新增 `test_scheduler` 测试目标、将新测试接入现有构建与测试流程、保留原有 M1 构建目标/测试目标/执行语义。禁止：修改 M1 Runtime 源码、修改原有 M1 测试逻辑、将 ADS 接入 M1 Runtime、提前创建真实执行层/仿真器/JSON 解析功能 | §13.1、§13.2、§13.6 G/H、§13.8、§14.2 |

> 说明：v1.1 的 Q1、Q2、Q4 已经项目负责人确认（上表），从 §18.1 待确认列表移除；剩余 Q3、Q5–Q12 均不阻塞 M2 第一批编码（处理阶段见 §18.1 与 §1.1）。“项目负责人已确认”记录日期：2026-12-28。

---

*文档结束（M2 技术架构设计 v1.2，2026-12-28，项目负责人确认 Q1/Q2/Q4）。本次仅修订六份设计文档，未编写任何 ADS 生产代码，未修改任何源码或构建配置，未编译、未测试。*

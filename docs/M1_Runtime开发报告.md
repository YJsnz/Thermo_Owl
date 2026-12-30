# Thermo_Owl M1 Runtime 任务管理框架开发报告

> 阶段命名说明（2026-12-28 M2 设计整理补充）：M1 统一指 Runtime 基础框架（本报告第一批与第二批）；ADS 调度算法、真实执行层、仿真器与对照实验统一归 M2（见 `docs/M2_ADS技术架构设计.md`）。下文历史记录保持原样，不作改写。

- 报告日期：2026-12-28
- 阶段：M1（Runtime 多任务运行框架——第一批：任务管理器）
- 范围：任务注册/启动/安全停止/状态查询/注销 + 统一 trampoline + 外部调度器预留接口
- 不在本次范围：ADS 调度器实现、九个业务任务的真实功能、服务端（均未触碰）

> 验证口径：本报告严格区分【已实际验证】【静态审查通过】【无法在本环境验证】。凡未真实编译运行者一律标注，绝不以“看起来完整”冒充通过。

---

## 1. 交付文件

### 1.1 新增（4 个）
| 文件 | 说明 |
| --- | --- |
| `firmware/include/task.h` | 任务模型：`task_desc_t`、`task_status_t`、`log_event_t`、`exec_log_t`（纯数据契约，与平台无关） |
| `firmware/runtime/task_manager.h` | 任务管理器对外接口 + `task_sched_ops_t`（ADS 预留） |
| `firmware/runtime/task_manager.c` | 任务管理器实现（仅依赖 `osal.h`） |
| `firmware/tests/test_task_manager.c` | 任务管理器独立测试 |

### 1.2 修改
| 文件 | 修改 |
| --- | --- |
| `firmware/include/thermo_owl.h` | `task_state_t` 增加 `TASK_STATE_STOPPING`、`TASK_STATE_STOPPED`；明确 `DONE`/`STOPPED` 语义 |
| `scripts/build_windows.bat` / `.sh` / `test_windows.bat` / `build_and_test.ps1` | 纳入 `test_task_manager.exe` 的编译与运行；修复 PowerShell 函数单元素数组 splat 被按字符展开的问题 |
| `CMakeLists.txt` | 新增 `owl_runtime` 库与 `test_task_manager` 目标/测试 |
| `firmware/runtime/task_manager.c`、`firmware/runtime/task_manager.h`、`firmware/tests/test_task_manager.c` | 第二轮修复：一次性任务 `DONE` 终态、`DONE` 语义、句柄回收、`strncpy` 警告（详见 §5.2） |
| `README.md`、`docs/项目总体设计.md`、`docs/多线程框架设计.md`、`docs/接口规范.md` | 同步状态枚举、任务 API、终态语义、落地状态与进度 |

---

## 2. 架构与设计

### 2.1 分层与解耦
- `task_manager.c` **只 include `task_manager.h` 与 `osal.h`**，内部的线程/时间/互斥量全部经 OSAL，**未出现任何 `<windows.h>`、pthread 或 OpenHarmony API**，符合平台隔离要求。
- 任务管理器**不依赖 ADS**：通过 `task_sched_ops_t`（函数指针表）预留 `on_task_ready / on_task_done / ctx`，trampoline 在每次周期释放时征询放行许可。M1 未注册调度器时“立即放行”，ADS 阶段可注入实现而不改任务管理器。

### 2.2 数据结构
- `task_desc_t`：`name / entry / arg / priority / stack_bytes / period_ms / deadline_ms / criticality`。
- 内部 `tcb_t`：在描述基础上追加 `id / state / thread(OSAL句柄) / stop_req / start_time_ms / run_count / last_exec_ms / total_exec_ms / last_error`。
- 任务表为**静态数组** `g_tasks[MAX_TASKS]`（`MAX_TASKS=16`），**无 malloc**，`task_unregister` 直接清槽 → 无内存泄漏，适配 Hi3861 资源受限。

### 2.3 状态机
```
register → CREATED
start    → READY → (trampoline) RUNNING ──(周期循环)──▶ …
                                    │
周期任务: stop → STOPPING → (线程自然退出 join) → STOPPED
一次性任务(period=0): 执行一次 ──(未被请求停止)──▶ DONE（终态，不被覆盖）
                        └─(执行期间收到停止请求)─▶ STOPPED
创建/启动失败或停止超时 → ERROR

DONE / STOPPED / ERROR / CREATED 均可再次 task_start 重启（回收旧句柄、重置统计）。
```

### 2.4 安全停止语义（不强制杀线程）
1. `task_stop` 置 `stop_req=1`、状态 `STOPPING`；
2. trampoline 的周期等待使用 **≤50ms 的分片 sleep**，及时检测 `stop_req` 后自然退出循环；
3. `task_stop` 调用 `osal_thread_join(timeout)` **等待线程自然退出**后置 `STOPPED`；
4. **不使用 `TerminateThread` 强制终止**（与第一阶段 OSAL 的 `osal_thread_stop` 强杀区分：此处走“请求 + join 自然退出”）。
5. join 超时才置 `ERROR` 并保留句柄供后续处理（不丢句柄）。
6. 一次性任务终态：执行完毕后在与“更新统计”同一临界区内一次性写入终态——未被请求停止写 `DONE`，执行期间收到停止请求写 `STOPPED`；随后立即 `return`，不再执行任何状态写入。
7. 对 `DONE` 任务调用 `task_stop`：不覆盖 `DONE`，仅 join 回收残留线程句柄并返回 `OWL_OK`。

### 2.5 资源约束
- 任务数量上限 `MAX_TASKS=16`，注册超限返回 `OWL_ERR_FULL`。
- 栈大小校验：`>=1024` 且 `256` 对齐、`<=64KB`。
- 停止后 `join` 释放线程句柄；`deinit` 额外回收一次性任务 DONE 后残留句柄，避免泄漏。

---

## 3. 功能对照（需求 → 实现）

| 需求 | 实现 | 状态 |
| --- | --- | --- |
| 任务描述结构体 | `task_desc_t`（名称/入口/参数/优先级/栈/周期/截止/关键度） | ✅ |
| 任务注册（查重/非法参数/数量上限） | `task_register`：`validate_desc` + 重名检测 + 容量检测 | ✅ |
| 任务启动（经 OSAL 建线程） | `task_start` → `osal_thread_create/start` | ✅ |
| 任务停止（安全停止） | `task_stop`：`stop_req` + 分片轮询 + `join` 自然退出 | ✅ |
| 任务状态（含 STOPPING/STOPPED 等） | `task_state_t` 扩展；trampoline 维护 | ✅ |
| 按名称查询状态 | `task_get_state(name)` / `task_query_status(name)` | ✅ |
| 任务注销（正确释放） | `task_unregister`：必要时先停，再清槽、回收句柄 | ✅ |
| 统一入口包装 + 退出流程 | `task_trampoline` 统一管理状态/周期/退出 | ✅ |
| 复用 OSAL、不直接用平台 API | 仅 include `osal.h` | ✅ |
| 不与 ADS 强耦合 + 预留接管接口 | `task_sched_ops_t` 注入 | ✅ |
| 资源有限、不无限建任务 | `MAX_TASKS=16` 静态表 | ✅ |

---

## 4. 测试覆盖（`test_task_manager.c`）

| 要求项 | 对应用例 |
| --- | --- |
| 正常注册 | `register normal -> id>0` |
| 重复注册 | `duplicate name rejected` |
| 非法参数 | NULL / 空名 / 非法优先级 / 空入口 / 栈过小 / deadline>period（6 例） |
| 任务启动 | `task_start OK` |
| 任务正常运行 | `task body executed (hits>0)` |
| 任务停止 | `task_stop OK` + `state STOPPED` |
| 任务状态查询 | `state RUNNING` / `status run_count>0` / `STOPPED` |
| 任务注销 | `unregister OK` + `count==0` + `query unregistered -> PARAM` |
| 资源释放 | 注册满 `MAX_TASKS` → 超限 `OWL_ERR_FULL`；全部注销后 `count==0`；可再次注册 |
| 多任务同时注册 | `register up to MAX_TASKS`、`count == MAX_TASKS` |
| 额外 | 重启再停止；一次性任务 `wait one-shot DONE`、`state DONE`；`stop on DONE returns OK`、`stop keeps DONE state`；`restart one-shot DONE`、`restart one-shot run_count reset to 1`（第二轮新增断言，未删除/降低原有断言） |

---

## 5. 编译与测试结果

### 5.1 本地真实测试结果（第一轮，用户普通 PowerShell 终端）
执行 `powershell -ExecutionPolicy Bypass -File scripts\build_and_test.ps1`：
- `thermo_owl.exe`、`test_osal.exe`、`test_task_manager.exe` **全部编译成功**；
- `test_osal` **全部通过**；
- `test_task_manager` 仅 1 项失败：`[FAIL] one-shot state DONE`（`[PASS] one-shot body ran once`）；
- 其余任务管理器用例（注册、重复注册、启动、运行、停止、重启、注销、任务数量上限、资源释放）全部通过；
- 编译警告：`firmware/tests/test_task_manager.c:32` `strncpy` 可能截断。

### 5.2 失败根因与修复（第二轮）
**根因**：`task_trampoline` 的一次性任务分支先写入 `DONE`（原第 102 行，且在锁外），随后函数末尾无条件执行 `set_state(t, TASK_STATE_STOPPED)`（原第 137 行），把 `DONE` 覆盖为 `STOPPED`。这是**终态写入被后续清理逻辑覆盖**，不是测试时序问题，也不应通过固定延时或删除断言绕过。

**修复内容**：

| 问题 | 修改文件 | 修复说明 |
| --- | --- | --- |
| 一次性任务 `DONE` 被覆盖 | `firmware/runtime/task_manager.c` | 一次性分支在更新统计的同一临界区内一次性写入终态（`stop_req ? STOPPED : DONE`）后立即 `return`；只有周期任务分支在停止循环结束后写 `STOPPED` |
| `task_stop` 覆盖 `DONE` | `firmware/runtime/task_manager.c` | 新增 `TASK_STATE_DONE` 分支：保持 `DONE` 不变，仅 join 回收残留线程句柄并返回 `OWL_OK` |
| `DONE`/`ERROR` 重启泄漏旧句柄 | `firmware/runtime/task_manager.c` | `task_start` 启动前将残留 `t->thread` 取出并在锁外 join 回收（失败则放回句柄、置 `ERROR` 并返回错误）；同时去掉重复加锁的冗余逻辑 |
| 注销时线程未退出即清槽 | `firmware/runtime/task_manager.c` | `task_unregister`：先停止活跃任务；有界等待 `STOPPING`（10ms×300=3s）；锁外 join 残留句柄，**join 成功后才清槽**，失败则恢复句柄并返回错误 |
| `strncpy` 截断警告 | `firmware/tests/test_task_manager.c` | `make_desc` 改为显式 `strlen` 长度检查 + `memcpy` + 补 `'\0'`，保证不越界且必然终止 |
| 名称复制的潜在截断 | `firmware/runtime/task_manager.c` | 三处名称复制改为已知长度的 `memcpy`（`desc.name` 已在校验阶段保证 `MAX_NAME` 字节内终止） |
| 测试依赖固定延时 | `firmware/tests/test_task_manager.c` | 新增 `wait_state` 状态轮询（超时 2s）等待一次性任务进入 `DONE`；新增断言：`DONE` 后 `task_stop` 保持 `DONE`、`DONE` 后重启再次完成且 `run_count` 重置为 1。未删除任何测试、未降低断言标准 |
| 终态语义未成文 | `firmware/include/thermo_owl.h`、`firmware/runtime/task_manager.h`、`docs/接口规范.md`、`docs/多线程框架设计.md` | 明确 `DONE` / `STOPPED` / `ERROR` 终态语义，以及 `task_stop(DONE)` 与重启约定 |

> 设计决策：先遵循原设计语义（`DONE` = 一次性任务自然完成；`STOPPED` = 被请求停止），因此**修改实现使其符合语义**，而不是修改语义迁就测试。

### 5.3 修复后的验证状态（如实记录）
- **本 agent 沙箱**：再次执行 `gcc -std=c11 -Wall -Wextra -O2 -Ifirmware/include -Ifirmware/runtime firmware/platform/windows/osal_windows.c firmware/runtime/task_manager.c firmware/tests/test_task_manager.c -o build/test_task_manager.exe`，结果为 `COMPILE_EXIT=1`、输出 0 字节（同第一阶段：沙箱拦截 gcc 编译子进程），**无法在沙箱完成真实编译与测试**。不伪造通过结果。
- **修复后尚未在本地实际运行**，请在普通 PowerShell 终端重新执行：
  ```
  powershell -ExecutionPolicy Bypass -File scripts\build_and_test.ps1
  ```
  要求与预期：三个程序全部重新编译且无编译警告；`test_osal` 全部通过；`test_task_manager` 全部通过并输出 `=== ALL PASS ===`；脚本最后打印 `[done] build & test OK`。
- **静态审查（未运行，仅审查）**：
  - `task_trampoline` 一次性分支写完终态后立即 `return`，不会被末尾周期路径覆盖；周期分支只在 `stop_req` 置位退出循环后写 `STOPPED`。
  - `task_stop` 对 `STOPPED`/`DONE`/`CREATED`/`STOPPING` 分支互斥，`DONE` 分支保持状态不变。
  - `task_start`、`task_unregister`、`task_stop` 的 join 均在锁外调用，锁内只做状态/句柄更新，锁获取与释放成对。
  - `task_unregister` / `deinit` 对残留句柄 join 成功后才释放任务槽位，避免线程访问已清空 TCB。
  - 未引入任何平台 API（仅 `osal.h`），与 ADS 仍保持解耦。

### 5.4 手动命令（不用脚本时，cmd / 项目根目录）
```
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\runtime firmware\platform\windows\osal_windows.c firmware\runtime\task_manager.c firmware\tests\test_task_manager.c -o build\test_task_manager.exe
build\test_task_manager.exe
```

---

## 6. 已知限制（不影响 M1 验收，M1 后续/ADS 阶段处理）

1. `release_count / miss_count / overrun_count` 等调度统计**尚未提供**——属 ADS 阶段经 `task_sched_ops_t` + 执行日志补齐。
2. `g_sched` 约定在任务启动前设置（未加锁读取）；ADS 接入时如需运行时切换再补同步。
3. `task_stop` 的 `join` 超时会置 `ERROR` 并保留句柄，需上层决定重试或注销（M1 正常负载下不会触发）。
4. 停止响应受“分片 sleep ≤50ms”上限约束，属设计取舍（非强制杀线程的代价）。
5. 一次性任务进入 `DONE` 后线程已结束，但句柄保留至 `task_stop` / `task_start` / `task_unregister` / `deinit` 之一被调用时回收（槽位仍被该任务占用，直至注销）。
6. `task_unregister` 在等待线程退出时带有界超时（`STOPPING` 等待 3s、join 2s）；超时返回错误并保留任务与句柄，不会在未确认线程退出时清槽。

---

## 7. 当前结论与是否进入后续（ADS）开发

- **第一轮本地真实测试**：三程序编译成功、`test_osal` 全部通过、`test_task_manager` 仅 `one-shot state DONE` 一项失败；已定位根因并在第二轮修复。
- **当前状态**：第二轮修复已完成代码、测试与文档更新；**修复后的本地复验尚未进行**（沙箱无法编译），待你在普通 PowerShell 终端重新执行 `scripts\build_and_test.ps1` 反馈结果。
- **建议**：修复后的 `test_osal` 与 `test_task_manager` 均为 `ALL PASS` 且无编译警告后，再进入 ADS 调度阶段。本次修复完成后暂停，等待本地重新验收；不进入 ADS 开发，不宣称修复后已实跑通过。

---

## 附录：本地手动命令（不用脚本时）
```
:: cmd，项目根目录
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\runtime firmware\platform\windows\osal_windows.c firmware\runtime\task_manager.c firmware\tests\test_task_manager.c -o build\test_task_manager.exe
build\test_task_manager.exe
```

---

# 第二批：九任务配置与依赖启停编排（M1 第二批）

- 报告日期：2026-12-28
- 范围：九任务统一配置/注册、依赖关系管理与环检测、拓扑启停编排、启动失败逆序回滚、逆序停止、测试事件记录与故障注入钩子、对应测试与构建接入
- 不在本次范围：ADS 调度器与仿真器、九线程真实业务实现、服务端、OpenHarmony 移植（均未触碰）
- 验证口径同第一批：严格区分【已实际验证】【静态审查通过】【无法在本环境验证】。

## 8. 第二批交付文件

### 8.1 新增（6 个）
| 文件 | 说明 |
| --- | --- |
| `firmware/runtime/task_config.h` | 九任务配置/注册接口声明 |
| `firmware/runtime/task_config.c` | 九任务静态配置表、占位入口、统一注册（失败原子回滚）、注销、管理器 ID 映射；栈合计编译期断言 |
| `firmware/runtime/task_runtime.h` | 依赖表、拓扑排序、启停编排结果结构、事件/故障钩子接口声明 |
| `firmware/runtime/task_runtime.c` | 依赖位图、完整性/环检测、确定性 Kahn 拓扑、启动编排与逆序回滚、逆序停止、事件回调 |
| `firmware/tests/test_task_runtime.c` | M1 第二批独立测试（T01–T12，含事件顺序与故障回滚验证） |
| `docs/M1_Runtime开发报告.md` 本批次章节 | 本补充章节 |

### 8.2 修改
| 文件 | 修改 |
| --- | --- |
| `firmware/include/thermo_owl.h` | 新增错误码 `OWL_ERR_DEP (-8)`、`OWL_ERR_CYCLE (-9)`；原有错误码值与状态枚举未改 |
| `firmware/include/task.h` | 新增统一 `task_id_t` 枚举与 `TASK_ID_COUNT 9`；`task_desc_t` 结构未修改 |
| `firmware/runtime/task_runtime.c` | 启动结果局部变量 `rc` 初始化为 `OWL_OK`，消除潜在未初始化读取路径 |
| `firmware/tests/test_task_runtime.c` | 在 T09 补充事件钩子默认关闭断言（`g_evt_n == 0`） |
| `CMakeLists.txt` | `owl_runtime` 加入 `task_config.c`、`task_runtime.c`；新增 `test_task_runtime` 目标与 CTest 用例 |
| `scripts/build_and_test.ps1` | 编译并运行 `test_task_runtime.exe` |
| `scripts/build_windows.bat` / `build_windows.sh` | 编译 `test_task_runtime.exe` |
| `scripts/test_windows.bat` | 运行 `test_task_runtime.exe` 并纳入合并退出码 |
| `README.md`、`docs/多线程框架设计.md`、`docs/接口规范.md`、`docs/项目总体设计.md` | 同步统一 ID、依赖语义、默认依赖表（含 Gimbal 待确认标记）、接口契约、错误码、落地状态与进度 |

## 9. 统一任务 ID 核对

| task_id | 枚举 | 配置任务名 |
| --- | --- | --- |
| 1 | `TASK_ID_SENSOR` | SensorTask |
| 2 | `TASK_ID_ALGORITHM` | AlgorithmTask |
| 3 | `TASK_ID_GIMBAL` | GimbalTask |
| 4 | `TASK_ID_OLED` | OLEDTask |
| 5 | `TASK_ID_TFT` | TFTTask |
| 6 | `TASK_ID_INPUT` | InputTask |
| 7 | `TASK_ID_NETWORK` | NetworkTask |
| 8 | `TASK_ID_SCHEDULER` | SchedulerTask |
| 9 | `TASK_ID_MONITOR` | MonitorTask |

- **代码位置核对**：`task.h` 枚举、`task_config.c` 配置表与名称、`task_runtime.c` 默认依赖表全部使用枚举名（未使用裸数字），其中 `TASK_ID_INPUT = 6` 对应 `InputTask`、`TASK_ID_NETWORK = 7` 对应 `NetworkTask`，未对调。
- **实验 JSON 核对**：`experiments/configs/task_set_s2_medium.json` 的 `task_id` 1..9 依次为 sensor / algorithm / gimbal / oled / tft / input / network / scheduler / monitor，与上表 task_id 一致；JSON 的 `name` 为小写实验任务名，不构成 ID 差异，**无需修改 JSON**。
- **测试核对**：`test_task_runtime.c` 的 `k_expect` 与 `T01` 显式断言 `ID 6 is InputTask`、`ID 7 is NetworkTask`。
- **文档核对**：`docs/多线程框架设计.md §3.2`、`docs/接口规范.md §3.5` 已写明同一套编号与 JSON 核对结论。

## 10. 设计与实现

### 10.1 配置与注册（`task_config`）
- 静态配置表 `g_config[10]`（下标 1..9）集中定义名称、占位入口、优先级、栈、周期、截止、关键度，与 `docs/多线程框架设计.md §3` 完全一致。
- 栈预算：`TASK_CONFIG_STACK_SUM` 为 20480 B，`_Static_assert(TASK_CONFIG_STACK_SUM <= 24u * 1024u)`；`_Static_assert(TASK_ID_COUNT == 9)`。
- 占位入口 `task_config_stub_entry` 仅 `(void)arg;`，源码与文档均明确“业务未实现”，避免误报业务完成。
- `task_config_register_all()`：只调用 `task_register` 登记元数据，**不创建线程**；第 k 个失败时按逆序注销本次已登记的 k-1 个任务并清映射，返回负错误码；成功返回 9。
- `task_config_unregister_all()`：仅注销本地记录且仍存在的任务，返回成功数量；外部已注销（`OWL_ERR_PARAM`）时清理本地过期映射。
- `task_config_manager_id()`：校验 id → 本地记录 → `task_get_state` 确认任务仍存在；过期映射清 0 并返回 `OWL_ERR_STATE`。

### 10.2 依赖关系与拓扑（`task_runtime`）
- 依赖位图 `g_dep_mask[task]`，bit(dep-1) 表示 `task` 依赖 `dep`；无动态分配、无动态内存。
- 依赖语义：**A 依赖 B 表示 B 必须先成功启动，A 才能启动**；仅用于生命周期顺序管理，不表示 A 等待 B 执行完成；本批无消息队列、无数据等待、无业务数据同步。
- 默认依赖（`task_runtime_deps_load_default`）：
  - AlgorithmTask → SensorTask
  - GimbalTask → AlgorithmTask（**待业务接口确认的初步依赖**，源码/文档/接口规范均已标注）
  - OLEDTask / TFTTask / NetworkTask → AlgorithmTask
  - InputTask / SchedulerTask / MonitorTask 无依赖
- `compute_topo()`：
  1. 仅收集“当前已注册”的配置任务（按名称查询任务管理器）；
  2. 完整性检查：已注册任务的依赖目标未注册 → `OWL_ERR_DEP`，`bad_task` 为依赖方 ID；
  3. 入度计算 + Kahn 拓扑，每轮选 ID 最小的零入度任务 → 顺序确定；
  4. 无可用零入度任务 → `OWL_ERR_CYCLE`。
- `task_runtime_dep_add()` 拒绝非法 id 与自依赖（`OWL_ERR_PARAM`），重复添加幂等。
- `task_runtime_dep_check(task)`：任务未注册 → `OWL_ERR_PARAM`；任一依赖未注册或状态不活跃 → `OWL_ERR_DEP`。
- 状态严格使用 `thermo_owl.h` 现有枚举；活跃判定为 READY / RUNNING / BLOCKED / SUSPENDED（M1 实际使用 READY / RUNNING），**未新增任何状态**。

### 10.3 启动编排与失败回滚（`task_runtime_start_all`）
- 先做拓扑/完整性/环检测；失败时不启动任何任务，`failed_id` 对依赖缺失记录依赖方 ID。
- 按拓扑顺序遍历已注册任务：
  - 已处于活跃状态的任务跳过：不计 `started`、不发事件、不参与回滚（原本运行任务不会被误停）；
  - 处于 STOPPING 视为状态冲突 → 记录失败并回滚本次已启动项；
  - `START_BEGIN` → 依赖满足检查 → 故障钩子（默认 NULL）→ `task_start`；
  - 成功：`START_OK`、计入 `launched[]` 与 `started`；
  - 失败：`START_FAIL`、记录 `failed_id/error` 并跳转回滚。
- 回滚：仅对本次 `launched[]` 按 **逆序** 发 `ROLLBACK_BEGIN`、调用 `task_stop`，成功 `rolled_back++` 并发 `ROLLBACK_OK`；单个取消失败只记录日志并继续回滚其余项。
- 返回值：成功 `OWL_OK`；失败返回首个错误码，`out` 中保留 `failed_id/error/started/rolled_back`。

### 10.4 逆序停止（`task_runtime_stop_all`）
- 先做同样的拓扑/完整性/环检测；失败时不停止任何任务并返回错误（T11 验证）。
- 按拓扑逆序遍历已注册任务，仅对活跃任务发 `STOP_BEGIN`、调用 `task_stop`、成功发 `STOP_OK` 并计数；非活跃（CREATED/STOPPED/DONE/ERROR/STOPPING）跳过。
- 单个停止失败继续停止其余任务，最终返回首个错误码与 `failed_id`。

### 10.5 测试专用事件与故障注入钩子
- `task_runtime_set_event_hook`：记录 `START_BEGIN / START_OK / START_FAIL / ROLLBACK_BEGIN / ROLLBACK_OK / STOP_BEGIN / STOP_OK` 及任务 ID；在调用线程同步回调。**默认 NULL**。
- `task_runtime_set_fault_hook`：在 `task_start` 前对指定任务注入失败返回码，用于验证失败记录与回滚。**默认 NULL**。
- 测试组 `begin_group/end_group` 均显式清空钩子；T09 在未注册任何事件钩子的情况下运行完整启停并断言 `g_evt_n == 0`，验证测试机制默认关闭且不影响正常 Runtime。
- 钩子为全局单回调，定位为单线程测试/观测用途，不承诺并发安全。

## 11. 新增测试覆盖（`firmware/tests/test_task_runtime.c`）

| 用例 | 覆盖点 | 关键断言 |
| --- | --- | --- |
| T01 配置完整性 | 9 项配置逐项匹配设计表、非法 id、栈预算、ID 名称 | 名称/优先级/栈/周期/截止/关键度；栈合计 20480 B ≤ 24 KB；ID 6=InputTask、ID 7=NetworkTask；配置与线程创建解耦 |
| T02 统一注册 | 管理器 ID 映射（含预注册偏移）、重复注册拒绝、注销清理 | 映射 i+1、全部 CREATED；重复注册失败不破坏已有任务；注销后映射清空 |
| T03 依赖缺失 | 完整性检查、依赖查询、拓扑、start_all 报错 | 注销 Sensor 后 validate/dep_check/topo/start_all 均 `OWL_ERR_DEP`，`failed_id=Algorithm`，不启动任务；无依赖子集校验通过 |
| T04 循环依赖 | 自依赖/非法 id、二节点环、三节点环、合法 DAG | 环返回 `OWL_ERR_CYCLE`，start_all 不启动任何任务并保持 CREATED |
| T05 拓扑排序 | 默认依赖顺序、确定性、自定义 DAG、未注册排除、缓冲区不足/NULL | 依赖先于依赖方；两次输出一致；Monitor→Sensor→Input 自定义 DAG 优先于 ID 顺序；`max=2`/NULL 返回 PARAM |
| T06 按依赖启动 | 事件钩子记录实际启动顺序 | 9 个 START_BEGIN/START_OK，无 FAIL/ROLLBACK/STOP；Sensor→Algorithm→Gimbal/OLED/TFT/Network |
| T07 失败回滚 | 故障注入于 InputTask、预运行 SensorTask、本次启动逆序回滚 | `started=4, rolled_back=4`；START_OK 顺序 Algorithm,Gimbal,OLED,TFT；ROLLBACK 顺序 TFT,OLED,Gimbal,Algorithm；Sensor 无 START/ROLLBACK 事件且保持 RUNNING；Input/后续任务保持 CREATED；清除故障后重启只启动剩余 8 个 |
| T08 逆序停止 | 事件记录停止顺序 | 9 个 STOP_BEGIN/STOP_OK；顺序严格等于拓扑逆序；依赖方先于 Algorithm、Algorithm 先于 Sensor；全部 STOPPED；可再次启停 |
| T09 并发运行 | 9 任务实际执行、周期持续、状态字段、事件钩子默认关闭 | 全部 run_count≥1，SchedulerTask≥3；状态/ID/名称/优先级/栈/周期/截止与配置一致、last_error=0；无事件钩子时 `g_evt_n==0` |
| T10 重复启停 | 幂等与边界 | 重复 start_all 启动 0、无事件、不重建线程（start_time 不变）；运行中 task_start→STATE；stop 幂等；stop_all 只停剩余活跃；可重启单个任务 |
| T11 运行中注销 | 运行中注销依赖方、停止边界 | 注销 Sensor 后 dep_check/validate=ERR_DEP；stop_all 报 DEP 且 stopped=0、Algorithm 仍 RUNNING；重注册后恢复并停 9 个；注销不存在任务→PARAM |
| T12 多轮稳定性 | 10 轮 start_all(9)/stop_all(9)、deinit/re-init | 每轮全部 RUNNING→STOPPED、count=9；重新初始化后可再次注册并完整启停 |

## 12. 构建与回归接入

- 原有 `test_osal.c`、`test_task_manager.c` 未改动；`task_manager.c` 未改动；`task_desc_t` 未改动。
- `CMakeLists.txt`：`owl_runtime` 纳入 `task_config.c`、`task_runtime.c`；新增 `test_task_runtime` 目标与 `add_test(NAME task_runtime ...)`。
- 四个脚本均加入 `test_task_runtime.exe`：
  - `scripts/build_and_test.ps1`：编译 4 个程序并依次运行 3 个测试；
  - `scripts/build_windows.bat` / `build_windows.sh`：编译 `test_task_runtime.exe`；
  - `scripts/test_windows.bat`：运行 `test_task_runtime.exe` 并合并退出码。
- 预计回归结果：`test_osal`、`test_task_manager`、`test_task_runtime` 全部 `ALL PASS`（**待本地实际执行确认**）。

## 13. 编译与测试结果（如实记录）

### 13.1 本 agent 沙箱执行结果
执行统一入口：
```
powershell -ExecutionPolicy Bypass -File ./scripts/build_and_test.ps1
```
输出：
- `gcc.exe (Rev6, Built by MSYS2 project) 16.2.0` 可查询到版本；
- `[build] thermo_owl.exe` 失败：`compile failed: build/thermo_owl.exe (exit 1)`，**无任何编译器 stderr 输出**；
- 另行单独编译 `test_task_runtime` 得到 `COMPILE_EXIT=1` 且无输出、`build/test_task_runtime.exe` 不存在；
- `gcc -fsyntax-only`、`gcc -E` 同样退出码 1 且无输出。

结论：与第一阶段/第一批记录一致，当前沙箱环境拦截 gcc 的编译子进程（cc1/as/ld），**无法在本环境完成真实编译与测试**。不能将沙箱失败判为代码编译错误，也不伪造测试通过。

### 13.2 静态审查（未运行，仅审查）
- 任务 ID 映射核对：枚举/配置表/默认依赖表/测试期望/实验 JSON 全部一致（InputTask=6、NetworkTask=7）。
- 接口一致性：`task_runtime.c` 实现的函数签名与 `task_runtime.h` 一一对应；`task_config.c` 与 `task_config.h` 对应；仅新增头文件包含关系为 `task_runtime → task_config/task_manager/osal`、`task_config → task_manager/osal`，无平台头文件、无 ADS 依赖。
- 依赖方向：`task_config.c`、`task_runtime.c` 仅 include 项目头文件与 `<string.h>`，未出现 `<windows.h>`、pthread、OpenHarmony API。
- 状态使用：`is_active_state` 仅引用现有 READY/RUNNING/BLOCKED/SUSPENDED 枚举，未新增状态。
- 边界与路径：`task_runtime_start_all` 所有 goto rollback 路径均给 `rc`/`res.error` 赋值；`rc` 已初始化为 `OWL_OK`；回滚数组仅包含本次成功启动项。
- 构建脚本：`build_and_test.ps1` 的 `Invoke-Gcc` 使用显式数组；`CMakeLists.txt`、`.bat`、`.sh` 的源文件列表与头文件包含路径一致。
- 测试断言：事件顺序、回滚顺序、占位/跳过行为、钩子默认关闭均有显式断言，未依赖固定延时（轮询超时 2s）。

### 13.3 本地复验命令（请在有完整 MSYS2/MinGW 的普通终端执行）
```
powershell -ExecutionPolicy Bypass -File scripts\build_and_test.ps1
```
预期：4 个程序全部编译成功且无警告；`test_osal`、`test_task_manager`、`test_task_runtime` 全部输出 `=== ALL PASS ===`；脚本输出 `[done] build & test OK`。
仅验证第二批测试的手动命令（cmd，项目根目录）：
```
gcc -std=c11 -Wall -Wextra -O2 -Ifirmware\include -Ifirmware\runtime firmware\platform\windows\osal_windows.c firmware\runtime\task_manager.c firmware\runtime\task_config.c firmware\runtime\task_runtime.c firmware\tests\test_task_runtime.c -o build\test_task_runtime.exe
build\test_task_runtime.exe
```

## 14. 已知限制与待确认事项

1. **GimbalTask → AlgorithmTask 依赖待业务接口确认**：当前仅作为默认依赖表的初步项保留，已在代码/接口文档标注；若调研确认云台不依赖融合结果，应调整或移除该依赖。
2. **依赖语义边界**：依赖只保证启动/停止顺序，不保证数据就绪；消息队列、快照发布/订阅与数据同步属于 M3，不在本批。
3. **占位入口非业务实现**：九个任务入口均为 `task_config_stub_entry`，只验证线程与生命周期，不代表传感器/滤波/显示/网络功能已完成。
4. **BLOCKED/SUSPENDED 未实际使用**：仅纳入活跃状态判定以兼容未来阶段；M1 实际为 READY/RUNNING。
5. **钩子为测试专用全局单回调**：不支持多回调注册，也不保证多线程并发设置安全；正常 Runtime 默认关闭。
6. **默认依赖表只在调用 `load_default` 后生效**：模块加载不会自动改变依赖表；`task_runtime_start_all` 要求依赖表与已注册任务一致。
7. **本环境未能真实编译/运行**：需在本地终端执行 §13.3 并反馈结果后，方可判定第二批验收通过。

## 15. M1 第二批验收清单

| 验收项 | 状态 |
| --- | --- |
| 九任务统一 ID（1..9，InputTask=6、NetworkTask=7）且 JSON 核对无差异 | ✅ 代码/文档/测试静态核对通过 |
| 九任务配置表与设计表一致、栈合计 ≤ 24 KB 编译期校验 | ✅ 代码/测试已写入 |
| 统一注册失败原子回滚、与线程创建解耦 | ✅ 代码/测试已写入 |
| 依赖完整性检查（`OWL_ERR_DEP`）、环检测（`OWL_ERR_CYCLE`）、确定性拓扑排序 | ✅ 代码/测试已写入 |
| GimbalTask → AlgorithmTask 标注“待业务接口确认” | ✅ 源码/设计文档/接口规范已标注 |
| 依赖仅用于启停顺序，不实现队列与数据同步 | ✅ 头文件/文档明确声明，未引入队列代码 |
| 启动顺序、停止顺序、失败回滚的事件记录测试 | ✅ T06/T07/T08 已覆盖（含逆序、仅本次、不误停预运行任务） |
| 故障注入钩子默认关闭、事件钩子默认关闭 | ✅ 默认 NULL；T09 断言无钩子无事件 |
| 使用现有任务状态、不修改 `task_desc_t` | ✅ 核对通过 |
| 不实现 ADS、不移植 OpenHarmony、不实现业务任务 | ✅ 核对通过 |
| 构建目标/脚本接入新模块与测试 | ✅ CMake + 4 个脚本已更新 |
| 文档同步更新 | ✅ 设计/接口/总体设计/报告/README 已更新 |
| 编译无警告、全部测试通过（含回归） | ⏳ **待本地执行 §13.3 验证**（沙箱 gcc 被拦截，无法在此判定） |
| M1 第二批验收通过 | ⏳ 待本地测试全部 `ALL PASS` 后确认 |

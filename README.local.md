# Thermo_Owl

> 全国大学生计算机系统能力大赛 · 题目三
> 基于 OpenHarmony 轻量系统与 Hi3861 开发板，实现温度采集、数据处理、OLED 温度曲线显示，并扩展多线程任务调度、数据管理与联网监控的嵌入式系统。

本仓库是 **Thermo_Owl 项目组** 的课程设计工程。当前阶段为 **第一层：Windows 本地模拟运行**。

---

## 1. 项目定位

Thermo_Owl 由四个功能域组成：

| 功能域 | 内容 |
| --- | --- |
| 感知层 | 温度 / 湿度 / 照度采集，卡尔曼滤波、趋势预测、异常检测 |
| 显示层 | SSD1309 OLED 温度曲线，TFT 热场重建显示，按键交互 |
| 调度层 | 九线程运行框架，FIFO / 固定优先级 / EDF / ADS 四组调度对照 |
| 服务层 | FastAPI + SQLite，REST API、WebSocket、历史数据查询与回放，MQTT 接入 |

**本项目的技术主线**：在资源受限的 Hi3861 上，用一套 **平台抽象层（OSAL）** 隔离操作系统差异，使业务逻辑（采集、融合、显示、通信、调度）在 Windows 与 OpenHarmony 之间零改动复用。

---

## 2. 三层开发策略

| 层次 | 目标平台 | 目的 | 状态 |
| --- | --- | --- | --- |
| **第一层** | Windows（gcc / MSYS2） | 脱离硬件完成业务逻辑、调度算法、对照实验、后端联调 | ✅ 进行中 |
| **第二层** | OpenHarmony 轻量系统 / Hi3861 | 用 OSAL 的 OpenHarmony 实现替换 Windows 实现，接入真实硬件 | ⏳ 待硬件到位 |
| **第三层** | 团队集成 | 与传感器驱动、OLED/TFT 驱动、联网模块对接，整机联调 | ⏳ 待成员交付 |

**关键约束（贯穿全程）**：

- 不把 Windows API 当作 OpenHarmony API。
- 不假设目标 SDK 中一定有 pthread。
- 不编造 OpenHarmony 的函数、头文件与硬件接口。
- 所有平台相关调用必须收敛到 `firmware/platform/` 之下，`app / runtime / ads` 只能依赖 `include/` 中的抽象接口。

---

## 3. 目标硬件与资源约束

| 项目 | Hi3861 平台事实 |
| --- | --- |
| 内核 | HarmonyOS LiteOS-M（轻量系统），CMSIS-RTOS2 风格的线程 / 互斥量 / 消息队列接口 |
| RAM | 芯片总 SRAM 约 288 KB，可供应用堆栈的余量远小于此 |
| 线程栈 | 单线程栈通常 1~4 KB 量级，**不可假设 9 个线程都能分到 8 KB 栈** |
| 主频 | 约 160 MHz，浮点能力弱（尽量定点或低频浮点） |

因此九线程框架必须做 **显式资源预算**（见 `docs/多线程框架设计.md`），调度器必须能处理 **过载**（见 `docs/ADS调度算法设计.md`）。

---

## 4. 开发环境（本机实测）

| 工具 | 版本 / 状态 |
| --- | --- |
| 操作系统 | Windows 11 |
| C 编译器 | gcc 16.2.0（MSYS2 UCRT64，target `x86_64-w64-mingw32`） |
| C++ 编译器 | g++ 16.2.0 |
| Python | 3.12.0（通过 `py` 启动器调用） |
| cmake / make / ninja | **未安装**（骨架提供 gcc 直接编译脚本；CMakeLists.txt 供有 cmake 的环境使用） |

> 说明：本机无 `make`/`cmake`，因此第一层编译以 `scripts/build_windows.bat`（cmd）与 `scripts/build_windows.sh`（Git Bash）直接调用 gcc 为准。

---

## 5. 目录结构

```
Thermo_Owl/                         (当前工作区根目录即项目根)
├── README.md                       项目总览（本文件）
├── docs/                           技术设计文档
│   ├── 项目总体设计.md              系统架构、分层、数据流、里程碑
│   ├── 多线程框架设计.md            九线程运行框架、资源预算、OSAL 设计
│   ├── ADS调度算法设计.md           ADS 调度算法完整规则
│   ├── 调度实验方案.md              FIFO/固定优先级/EDF/ADS 四组对照实验方案
│   └── 接口规范.md                  统一接口契约，供其他成员接入
│
├── firmware/                       固件（C）—— 第一层 Windows 可独立编译
│   ├── app/                        应用层：业务任务与模拟数据源（不依赖平台）
│   ├── runtime/                    运行时框架：任务管理、线程池、监控
│   ├── ads/                        调度算法：FIFO/FP/EDF/ADS + 离散事件仿真器
│   ├── platform/
│   │   ├── windows/                OSAL 的 Windows 实现（Win32）
│   │   └── openharmony/            OSAL 的 OpenHarmony 实现（CMSIS-RTOS2，待移植）
│   ├── include/                    公共抽象接口（osal / task / scheduler / contracts）
│   └── tests/                      单元测试与冒烟测试
│
├── server/                         服务端（Python / FastAPI）
│   ├── app/
│   │   ├── api/                    REST API 路由
│   │   ├── storage/                SQLite 数据访问层
│   │   ├── mqtt/                   MQTT 接入与解析
│   │   └── experiments/            实验数据入库与查询
│   ├── tests/
│   └── requirements.txt
│
├── experiments/                    调度对照实验产物
│   ├── configs/                    任务集与场景配置（JSON）
│   ├── results/                    仿真输出数据（CSV）
│   └── reports/                    实验报告与图表
│
└── scripts/                        构建 / 运行 / 测试脚本
```

---

## 6. 当前进度

**第一阶段（项目骨架与技术设计）已完成**：

- ✅ 目录结构
- ✅ `README.md`
- ✅ 项目总体设计、多线程框架设计、ADS 调度算法设计、调度实验方案、接口规范 五份文档
- ✅ 可编译骨架（OSAL 抽象 + Windows 核心实现：线程/时间/互斥/队列/日志 + 骨架入口 + 冒烟测试），已通过第一阶段验收（见 `docs/第一阶段验收报告.md`）
- ⏳ 九线程业务代码（下一阶段）
- ⏳ ADS 调度器与仿真器实现（下一阶段）
- ⏳ FastAPI 服务端实现（后续阶段）

**M1（Runtime 任务管理框架）进行中**：

- ✅ 第一批：`firmware/include/task.h`、`firmware/runtime/task_manager.h`、`firmware/runtime/task_manager.c`、`firmware/tests/test_task_manager.c`
  - 任务注册/启动/安全停止/状态查询/注销、统一 trampoline、外部调度器（ADS）预留接口
- ✅ 第二批：`firmware/runtime/task_config.h/.c`、`firmware/runtime/task_runtime.h/.c`、`firmware/tests/test_task_runtime.c`
  - 九任务统一编号（1..9）与配置/注册、依赖完整性与环检测、确定性拓扑排序、启动失败逆序回滚、按依赖逆序停止、默认关闭的事件/故障注入钩子
  - 依赖仅用于启动/停止顺序，不实现数据队列与业务同步；GimbalTask → AlgorithmTask 为待业务接口确认的初步依赖
- ⏳ ADS 调度器接管、九线程业务实现（后续阶段，不属 M1 基础 Runtime 验收范围）
- 详见 `docs/M1_Runtime开发报告.md`

> 骨架代码仅用于验证「抽象接口 + 平台实现 + 构建脚本」这条链路可编译、可运行，**不含**业务逻辑。

---

## 7. 快速开始（Windows）

```bat
:: 1. 编译骨架（cmd）
scripts\build_windows.bat

:: 2. 运行骨架入口
scripts\run_windows.bat

:: 3. 运行全部测试（含 test_task_runtime）
scripts\test_windows.bat

:: 4. 或使用统一入口一键编译并测试
powershell -ExecutionPolicy Bypass -File scripts\build_and_test.ps1
```

Git Bash 用户可使用：

```bash
bash scripts/build_windows.sh && ./build/thermo_owl.exe
```

预期：入口程序打印 Thermo_Owl 版本信息、OSAL 时间读数，冒烟测试验证时间单调性与延时精度后返回 0。

---

## 8. 团队分工

| 成员 | 负责内容 |
| --- | --- |
| **王嘉萌（组长）** | 多线程运行框架；ADS 调度算法；九线程框架与任务管理；四组调度对照实验；调度性能统计与实验报告；FastAPI 服务端；SQLite 数据库与数据管理；REST/WebSocket/历史查询与回放；接口集成 |
| 清宇 | 温度/湿度/照度传感器驱动；卡尔曼滤波、趋势预测、异常检测；双轴云台控制；热场重建 |
| 王森 | SSD1309 OLED 驱动；温度曲线绘制；TFT 热场显示；按键交互 |
| 肖振豪 | Hi3861 板端联网；MQTT 通信；Vue Web 工作台；AI 实验助手 |

> 其他成员当前尚未交付代码。架构上通过 `docs/接口规范.md` 定义边界接口，任何人按接口实现即可接入，互不阻塞。

---

## 9. 文档索引

- 系统架构：[docs/项目总体设计.md](docs/项目总体设计.md)
- 多线程框架：[docs/多线程框架设计.md](docs/多线程框架设计.md)
- ADS 调度算法：[docs/ADS调度算法设计.md](docs/ADS调度算法设计.md)
- 调度实验方案：[docs/调度实验方案.md](docs/调度实验方案.md)
- 统一接口规范：[docs/接口规范.md](docs/接口规范.md)

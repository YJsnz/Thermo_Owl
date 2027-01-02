<p align="center">
  <img src="docs/photo/%E6%B5%B7%E6%8A%A5.png" width="900" alt="Thermo_Owl 项目展示海报">
</p>

<p align="center">
  <img src="docs/assets/branding/project-logo.png" width="300" alt="Thermo_Owl 项目总标识">
</p>

# Thermo_Owl

**基于 OpenHarmony 的嵌入式环境监测与空间热场分析系统**

燕山大学 · 软件工程 · 操作系统课程设计

`C / C++` · `OpenHarmony / LiteOS-M` · `BearPi-HM Nano` · `ESP32` · `FastAPI` · `Vue 3` · `SQLite`

[项目 Wiki](https://github.com/YJsnz/Thermo_Owl/wiki) · [总体设计](docs/设计方案.md) · [技术说明](docs/技术说明.md) · [接线图](docs/wiring/README.md) · [开发与验收](TODO.md)

> **开发状态：** 核心驱动、调度框架、双屏显示、热场分析和 OwlLAB 工作台的软件模块已陆续集成；已有独立板级与双板台架实测记录，正式固件整机联调和长期验收仍在进行。主机仿真、台架实测与正式整机验收分开记录。

## 01 · 项目简介

Thermo_Owl 从一道操作系统课设原题出发：在小熊派上基于 OpenHarmony 使用 C 语言编写 OLED 驱动，持续采集环境温度，并在屏幕上绘制温度随时间变化的曲线。

在此基础上，项目引入应用级多线程调度、双板协作、红外逐点测温、空间热场重建以及局域网可视化工作台。设计目标是在不依赖电脑的情况下保留板端基本采集与显示能力，同时提供可回放、可分析、可复现实验的完整软件系统。

| 层级 | 核心目标 |
| --- | --- |
| P0 · 课程原题 | 自写 SSD1309 驱动、温湿度采集、历史缓存和离线 OLED 曲线 |
| P0 · 操作系统 | 九线程 Runtime、OSAL 平台抽象、同步机制、ADS 自适应调度与策略对照 |
| P1 · 工程拓展 | ESP32 彩屏、双轴云台、空间标定、红外测温与热场显示 |
| P2 · 数据应用 | OwlLAB 工作台、历史回放、实验诊断、可选 AI 分析助手 |

## 02 · 外观与交互

<p align="center">
  <img src="docs/photo/%E6%AD%A3%E9%9D%A2.png" width="47%" alt="Thermo_Owl 正面"><img src="docs/photo/%E8%83%8C%E9%9D%A2.png" width="47%" alt="Thermo_Owl 背面">
  <br>
  <img src="docs/photo/%E5%B7%A6%E4%BE%A7%E9%9D%A2.png" width="47%" alt="Thermo_Owl 左侧面"><img src="docs/photo/%E5%8F%B3%E4%BE%A7%E9%9D%A2.png" width="47%" alt="Thermo_Owl 右侧面">
</p>

结构设计采用双屏布局与顶部双轴云台，兼顾外设固定、散热、接线和机械安装空间。

[项目展示图库](https://github.com/YJsnz/Thermo_Owl/wiki/Gallery) · [V2.9 结构图纸](docs/design_housing/) · [展示视频](docs/video/格莱美展示.mp4)

## 03 · 功能模块

| 模块 | 主要实现 |
| --- | --- |
| 环境感知与 OLED | DHT11 温湿度、BH1750 光照、SSD1309 128×64 驱动；环形历史缓存、差异页刷新、缺测断线 |
| 多线程与 ADS | 任务与资源管理、共享快照、互斥与消息同步；FIFO / FP / EDF / ADS 四种调度策略 |
| 信号处理 | 样本质量校验、双侧 CUSUM 变化检测、卡尔曼估计与短时预测 |
| 空间热场 | 照片标定、双轴红外逐点采样、网格与有效掩码、等温线和风险图层 |
| 双屏控制 | OLED 显示时间信息，ESP32 TFT 显示空间与点测信息；F1/F2 交互及运动保护 |
| OwlLAB | 环境曲线、热场地图、调度诊断、实验助手；REST / WebSocket、历史补拉与 SQLite 存储 |
| AI 实验助手 | 可选 DeepSeek 服务端代理，证据查询、实验建议与本地规则回退；不在仓库保存密钥 |

空气温度、表面温度和插值估计是不同的数据类型。逐点扫描跨越多个采样时刻，不等同于瞬时热成像。

## 04 · 系统架构

以下为总体架构与目标数据流；虚线表示仍待板端联网接入的链路。

```mermaid
flowchart TD
    D["DHT11 温湿度 / BH1750 光照"] --> B["BearPi-HM Nano<br/>OpenHarmony / LiteOS-M"]
    B --> O["SSD1309 OLED<br/>温度时间曲线"]
    B <-->|UART| E["ESP32<br/>外设与执行端"]
    I["GD60914F 红外"] --> E
    E --> T["ST7796S TFT<br/>空间热场"]
    E --> G["双轴 SG90"]
    B -.->|Wi-Fi / MQTT 待联调| S["FastAPI + SQLite"]
    E <-->|USB 串口| S
    S <-->|REST / WebSocket| W["OwlLAB · Vue 3"]
    S --> A["可选 AI 分析"]
```

- **BearPi：** 环境采集、OLED、应用调度、数据处理及双板协作。
- **ESP32：** 彩屏、红外传感器及双轴运动执行，各独立固件仍需正式整合。
- **电脑端：** 历史存储、标定、热场工作台、实验分析与可选模型代理。

详细说明：[系统架构](https://github.com/YJsnz/Thermo_Owl/wiki/Architecture) · [双板通信](docs/design_system/双板通信与执行方案.md) · [接口规范](docs/design_system/接口规范.md)

## 05 · 操作系统设计与 ADS 实验

ADS（Adaptive Deadline-budget Scheduling，自适应截止时间-预算调度）是本项目的应用级调度研究重点。LiteOS-M 管理内核线程；ADS 负责应用作业释放、截止时间排序、预算、执行许可与负载反馈，避免将其描述为替代操作系统内核的调度器。

| 组成 | 设计要点 |
| --- | --- |
| OSAL | 隔离 Windows 与 OpenHarmony CMSIS-RTOS2 平台接口 |
| Runtime | 九线程任务生命周期、依赖关系及同步通知 |
| ADS | 依据关键度与截止时间发放许可，过载时削减低关键度服务 |
| ADS v2 | 可选忙占比 EWMA、弹性梯度降级及受 EDF-VD 启发的关键度保护 |

**主机仿真实验示例（S3，60 秒，统一原始负载 4,320 个作业）：**

| 策略 | 完成关键任务 | 算法任务 P95 响应 | 总完成作业 | TFT 完成 | 监控完成 |
| --- | ---: | ---: | ---: | ---: | ---: |
| EDF | 2100/2100 | 111 ms | 3935 | 168 | 47 |
| ADS | 2100/2100 | 85 ms | 3721 | 1 | 0 |
| ADS v2 | 2100/2100 | 85 ms | 3987 | 134 | 133 |

该组结果展示了算法任务延迟与后台服务质量之间的权衡，并非所有负载下的普遍性能提升，也不是实际开发板上的实时性能或最坏时限保证。当前板端启动工程默认使用原版 ADS，v2 为可选软件增强。

[多线程设计](docs/design_system/多线程框架设计.md) · [ADS 算法](docs/design_calculate/ADS调度算法设计.md) · [实验方案](docs/design_calculate/调度实验方案.md) · [复测数据与审核记录](https://github.com/YJsnz/Thermo_Owl/pull/52) · [调度 Wiki](https://github.com/YJsnz/Thermo_Owl/wiki/Scheduling)

## 06 · 硬件组成

| 硬件 | 用途 |
| --- | --- |
| BearPi-HM Nano（Hi3861） | OpenHarmony 主控、环境采集与 OLED |
| ESP32 | 彩屏、红外与云台外设控制 |
| SSD1309 OLED（128×64） | 温度时间曲线 |
| ST7796S TFT（3.5 英寸，480×320） | 点测、空间热场及图层 |
| DHT11 / BH1750 | 环境温湿度与光照 |
| GD60914F | 红外表面测温 |
| SG90 × 2 | 双轴扫描云台 |
| V2.9 3D 打印结构 | 双屏外壳、固定件、云台支架 |

详细接线、供电隔离和引脚复用见 [硬件接线文档](docs/wiring/README.md)。未完成标定及机械限位验收前，不启用真实扫描。

## 07 · 快速开始

### 电脑端 OwlLAB（无需连接开发板）

安装 Python、Node.js 20.19+ 或 22.12+ 及 npm。以下命令从准备存放仓库的目录开始，在 Windows PowerShell 中先克隆并构建前端，再启动本机离线服务：

```powershell
git clone https://github.com/YJsnz/Thermo_Owl.git
cd Thermo_Owl

cd web
npm ci
npm run build
cd ..

py -m pip install -r server/requirements.txt
$env:THERMO_MQTT_ENABLED = "0"
py -m uvicorn server.app.main:app --host 127.0.0.1 --port 8000
```

在浏览器打开 [http://127.0.0.1:8000](http://127.0.0.1:8000)。未连接设备时使用离线功能或明确标记的 SIM 预览，不将模拟值当作实测。默认无需 MQTT 或付费模型；真实联网配置与密钥仅保存在本机环境中，不提交 Git 仓库。

### BearPi OLED 演示与调度启动工程

使用 [BearPi SDK](https://gitee.com/bearpi/bearpi-hm_nano) 提交 `275854412f9d3f1b8fae62aeef25b81095b449ac`，产品名 `BearPi-HM_Nano`。

首次成功构建的环境：Ubuntu 24.04、Python 3.12.3、RISC-V GCC 7.3.0、GN 1000、Ninja 1.13.2、SCons 4.5.2。

在已配置 SDK 工具链的 Linux 环境中，根据需要选择一个独立演示构建：

```bash
# OLED 离线模拟温度曲线
bash firmware/app/oled_demo/build-sdk.sh /path/to/bearpi

# 九线程与 ADS 启动验证（单独的演示工程）
bash firmware/app/sched_bringup/build-sdk.sh /path/to/bearpi
```

完整镜像输出路径：`out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin`（位于 SDK 中）。使用 HiBurn 下载前请核对镜像与 COM 口并备份原固件；烧录会覆盖原程序。串口调试为 115200 8N1。

[板级自检](firmware/app/bringup/README.md) · [OLED 演示](firmware/app/oled_demo/README.md) · [调度启动工程](firmware/app/sched_bringup/README.md) · [ESP32 独立固件](esp32/README.md)

## 08 · 测试与验收

| 验证层级 | 已有证据 | 验收边界 |
| --- | --- | --- |
| OLED 上板 | [模拟曲线记录](traces/oled-simulation/README.md) | 已确认显示、刷新及独立供电；该次为模拟输入 |
| 双板台架 | [接线与实测摘要](traces/dual-board-bringup/README.md) | 临时固件验证实时采集、屏幕、红外和 UART PING/PONG；非正式整机固件 |
| OS 调度 | [#50](https://github.com/YJsnz/Thermo_Owl/pull/50)、[#52](https://github.com/YJsnz/Thermo_Owl/pull/52) | 主机回归、仿真与 OSAL 替身；真实板端九线程性能待验 |
| Web / Server | [#56 独立复审](https://github.com/YJsnz/Thermo_Owl/pull/56) | 62 项前端测试、16 项服务端测试和生产构建在该审核版本通过 |
| AI 代理 | [#58 独立复审](https://github.com/YJsnz/Thermo_Owl/pull/58) | 鉴权、限流、模拟代理与回退通过；未使用真实付费模型验收 |

前后端软件回归命令（在仓库根目录运行）：

```powershell
py -m unittest discover -s server/tests -v
cd web
npm test
npm run build
```

C 主机测试、故障注入及回放见 [tests/host](tests/host/README.md)。联网配网与一键启动脚本正在独立开发（[#57](https://github.com/YJsnz/Thermo_Owl/pull/57)、[#60](https://github.com/YJsnz/Thermo_Owl/pull/60)）；正式整机运行、长期稳定性、空间测量精度和真实调度数据仍需完成验收。

## 09 · 仓库结构与文档

```text
Thermo_Owl/
├── firmware/      小熊派固件、驱动、Runtime、ADS、算法及渲染
├── esp32/         ESP32 彩屏、传感器及云台工程
├── contracts/     数据契约与接口样例
├── server/        FastAPI、SQLite、标定与 AI 代理
├── web/           OwlLAB Vue 3 工作台
├── config/        集中参数配置
├── experiments/   调度实验及对照数据
├── tests/         主机、设备及集成测试
├── traces/        上板记录、回放与实验材料
├── scripts/       构建与辅助脚本
└── docs/          总体设计、技术资料、结构、接线及展示素材
```

| 文档 | 内容 |
| --- | --- |
| [项目 Wiki](https://github.com/YJsnz/Thermo_Owl/wiki) | 架构、开发、硬件、实验与验收的统一入口 |
| [设计方案](docs/设计方案.md) / [技术说明](docs/技术说明.md) | 需求、实现原理、接口、实验与验收 |
| [项目结构设计](docs/项目结构设计.md) / [文档目录](docs/README.md) | 目录职责、资料导航 |
| [服务端设计](docs/design_system/服务端与数据存储设计.md) | 数据存储、通讯及 API |
| [开发与验收清单](TODO.md) | 分阶段目标与原始证据索引 |
| [项目分工表](docs/项目分工表.md) | 成员职责、共享接口与验收分工 |

## 10 · 项目团队

**Thermo_Owl · 燕山大学操作系统课程设计小组**

清宇 · 王嘉萌 · 王森 · 肖振豪

从板端温度曲线出发，将操作系统原理、嵌入式驱动、实时调度和数据可视化落实到同一个可验证的工程中。

<p align="center">
  <img src="docs/assets/branding/product-symbol.png" width="64" alt="Thermo_Owl 产品标识"><br>
  <a href="docs/design_system/品牌标识使用规范.md">品牌标识</a> · <a href="https://github.com/YJsnz/Thermo_Owl/wiki">项目 Wiki</a>
</p>

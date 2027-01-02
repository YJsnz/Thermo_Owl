<div align="center">

<img src="docs/photo/logo.png" width="460" alt="Thermo_Owl Logo">

# Thermo_Owl

**面向实时调度与空间热场感知的双板嵌入式物联网监测系统**

`OpenHarmony LiteOS-M (Hi3861)` · `ESP32 DevKit` · `FastAPI + SQLite` · `MQTT v1` · `Vue 3 (OwlLAB)`

[系统概述](#系统概述) · [整机展示](#整机展示) · [系统架构](#系统架构) · [模块状态](#模块交付与验证状态) · [快速启动](#快速启动) · [仓库结构](#仓库结构) · [文档中心](#文档中心)

</div>

---

## 系统概述

**Thermo_Owl** 是一套集 **离线连续环境监测、自适应实时任务调度、双轴云台空间热场扫描与 Web 可视化工作台** 于一体的双板嵌入式物联网系统。系统采用主控与执行解耦架构：即便脱离上位机或断开局域网，小熊派主控板仍可独立完成环境采集、异常检测与 SSD1309 温度曲线渲染，ESP32 执行端仍可在本地维持限位、急停与热场等温线显示。

### 核心能力

| 子系统 | 关键特性 |
| :--- | :--- |
| **BearPi-HM Nano 主控端**<br>（Hi3861 / LiteOS-M） | DHT11 温湿度与 BH1750 光照采集；自研 SSD1309 差异页刷新与 M4 多级历史摘要（保留合法 `0°C` 与缺测断线）；双侧 CUSUM 变点检测与二维温度卡尔曼滤波（含 30s/60s 预测评估）；九线程协作框架与 **ADS（自适应截止时间-预算调度）** 四策略（FIFO / FP / EDF / ADS）对照框架。 |
| **ESP32 DevKit 执行端**<br>（Arduino / LovyanGFX） | 3.5 英寸 ST7796S（480×320 SPI）等温线与热场分块渲染；GD60914F 红外非接触测温；双轴 SG90 同步三次轨迹规划、软硬限位、未标定保护、`STOP` 代次撤销与失联看门狗；独立 5V 舵机供电与 `UART2` 双向通信。 |
| **FastAPI 本机服务端**<br>（Python / SQLite / MQTT v1） | 复用 `contracts/v1` JSON Schema 与语义校验器；支持 MQTT QoS 1 遥测入库、幂等去重、REST 游标回补与 WebSocket 实时推送；提供标定版本库、云台控制 REST/WS 桥接以及 **DeepSeek AI 助手安全代理**（支持本地统计回退）。 |
| **OwlLAB Web 工作台**<br>（Vue 3 / Vite） | 实时空气温度/湿度/照度监测与质量状态指示；7×7 红外热场扫描、31×21 双线性渲染、等温线叠加与 4+1 单应标定；九线程与 ADS 调度诊断面板；集成 **OwlBot** 智能助手与异常通知中心。 |

---

## 整机展示

<table>
  <tr>
    <td align="center" width="50%">
      <img src="docs/photo/正面.png" width="100%" alt="Thermo_Owl 整机正面">
      <br><sub>正面视图</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/photo/背面.png" width="100%" alt="Thermo_Owl 整机背面">
      <br><sub>背面视图</sub>
    </td>
  </tr>
  <tr>
    <td align="center" width="50%">
      <img src="docs/photo/左侧面.png" width="100%" alt="Thermo_Owl 整机左侧面">
      <br><sub>左侧面视图</sub>
    </td>
    <td align="center" width="50%">
      <img src="docs/photo/右侧面.png" width="100%" alt="Thermo_Owl 整机右侧面">
      <br><sub>右侧面视图</sub>
    </td>
  </tr>
</table>

- 相关展示资源：[项目海报](docs/photo/海报.png) · [演示视频（格莱美展示）](docs/video/格莱美展示.mp4) · [OwlBot 状态形象素材](docs/OwlBot/OwlBot待机.png)

---

## 系统架构

```mermaid
flowchart LR
  subgraph EDGE["边缘双板硬件层"]
    BP["BearPi-HM Nano (Hi3861)\nDHT11 / BH1750 / OLED\nCUSUM + 2D Kalman + ADS"]
    ESP["ESP32 DevKit\nST7796S TFT / GD60914F IR\n双轴 SG90 + 本地限位/STOP"]
    BP <-->|"UART 115200 8N1\n3.3V 共地"| ESP
  end

  subgraph BROKER["局域网消息层"]
    MQTT["Mosquitto MQTT Broker\nQoS 1 · ts/v1/{device}/*"]
  end

  subgraph HOST["本机服务与持久化层"]
    API["FastAPI Service\ncontracts/v1 校验 / 标定 / 云台桥接"]
    DB["SQLite\ntelemetry.db + 标定库"]
    AI["DeepSeek 安全代理\n本地统计回退"]
    API <--> DB
    API <--> AI
  end

  subgraph UI["OwlLAB 交互工作台"]
    WEB["Vue 3 + Vite\n环境曲线 / 7x7 热场 / 调度诊断 / OwlBot"]
  end

  BP -->|"env / os / ack / point"| MQTT
  MQTT -->|"cmd"| BP
  MQTT <--> API
  API <-->|"REST 游标回补 + WebSocket"| WEB
```

### 硬件清单与供电红线

| 模块 | 规格 / 型号 | 核心接口与说明 |
| :--- | :--- | :--- |
| 主控板 | BearPi-HM Nano（Hi3861） | `IO00/01` I²C1（OLED `0x3C` + BH1750 `0x23`）、`IO07` DHT11、`IO05/06` UART1、`IO11/12` F1/F2 |
| 执行板 | ESP32 DevKit | `D18/23/19/5/16/17` SPI3 彩屏、`D21/22` GD60914F（`0x18`）、`D13/14` 双路 PWM、`D26/27` UART2 |
| 显示屏 | 1.54"/2.42" SSD1309（128×64）+ 3.5" ST7796S（480×320） | 双屏独立刷新，主控 OLED 离线持续工作 |
| 执行机构 | 双轴 SG90 云台 + V2.9 打印结构件 | **舵机必须使用独立 5V 稳压供电并与双板共地**，严禁接入任一板 `3V3` / `VIN` |

> **安全红线**：两块开发板 `3V3` 各自独立严禁并联；ESP32 `D26`（`UART2_RX`）须关闭内部上拉以避免影响 Hi3861 `IO06` 启动采样；未完成限位与标定验证前禁止启动实扫。完整引脚表、面包板配电与上电自查见 [接线图与上电自查](docs/wiring/README.md)。

---

## 模块交付与验证状态

| 模块 | 当前状态 | 说明与边界 |
| :--- | :--- | :--- |
| `contracts/v1` 数据契约 | ✅ 已合入 · 校验通过 | 覆盖 `env` / `point` / `os` / `cmd` / `ack` / `calibration` JSON Schema 与语义校验。 |
| BearPi 基础系统与离线曲线 | ✅ 已上板实测 | 串口心跳、F1/F2 消抖、OLED 模拟曲线独立供电运行已验证；长期多级摘要与传感器持续联调待收尾。 |
| `signal` 滤波与异常检测 | ✅ 主机测试通过 | 双侧 CUSUM、2D 卡尔曼、30s/60s 预测评估及七天加速回放均通过主机验证。 |
| `ads` 实时调度与仿真实验 | ✅ 软件验证通过 | FIFO / FP / EDF / ADS 四策略与仿真器共用调度核心，已产出多场景对照实验。 |
| `esp32` 彩屏与云台控制 | ✅ 编译与单机验证通过 | ST7796S 等温线分块渲染、双轴三次轨迹与安全保护编译通过；双板 UART `PING/PONG` 已实测。 |
| `server` FastAPI 与安全代理 | ✅ 已合入 · 测试通过 | 含独立遥测库、云台控制桥接、DeepSeek 安全代理（PR #58 已合并）；**16/16** 服务端单元测试通过。 |
| `web` OwlLAB 工作台 | ✅ 已合入 · 构建通过 | 含环境曲线、7×7 热场、调度诊断、OwlBot 助手与实时/SIM 隔离（PR #56 已合并）；**62/62** Vitest 通过、Vite 构建通过。 |
| 整机长时间联调与现场验收 | ⏳ 持续推进 | 完整硬件限位、`STOP` 现场响应、长时间断流重连与实物定位误差归档为整机联调事项。 |

---

## 快速启动

### 1. 本机服务端（FastAPI）

环境要求：Python 3.10+。

```powershell
py -m pip install -r server/requirements.txt
Copy-Item server/.env.example server/.env.local
# 按需编辑 server/.env.local（THERMO_ALLOWED_DEVICES、MQTT 与模型配置）
# 无 Broker 时可设置 THERMO_MQTT_ENABLED=0 离线启动
py -m uvicorn server.app.main:app --host 127.0.0.1 --port 8000
```

运行服务端单元测试：

```powershell
py -m unittest discover -s server/tests -v
```

### 2. Web 工作台（OwlLAB）

环境要求：Node.js 20.19+ 或 22.12+（见 `web/package.json` `engines`）。

```powershell
cd web
npm ci
npm run dev       # 本地开发服务
npm test          # 运行 Vitest 单元测试
npm run build     # 生产构建
```

### 3. 主控固件构建与烧录（BearPi-HM Nano）

- **SDK 基线**：[BearPi-HM_Nano](https://gitee.com/bearpi/bearpi-hm_nano) 提交 `275854412f9d3f1b8fae62aeef25b81095b449ac`，产品名 `BearPi-HM_Nano`。
- **构建环境**：Ubuntu 24.04、Python 3.12.3、RISC-V GCC 7.3.0、GN 1000、Ninja 1.13.2、SCons 4.5.2。
- **构建步骤**（最小自检示例）：将 `firmware/app/bringup/BUILD.gn`、`bringup.c` 及 `firmware/board/` 下的按键驱动复制到 SDK `applications/BearPi/BearPi-HM_Nano/sample/thermo_bringup/`，在上级 `sample/BUILD.gn` 中仅启用 `thermo_bringup:thermo_bringup`，然后执行：

```sh
python build.py BearPi-HM_Nano
```

- **烧录方式**：在 Windows 下使用 HiBurn 选择生成的 `out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin` 与对应 COM 口，按 `RESET` 进入下载窗口，烧录后以 `115200 8N1` 监听串口。排障细节见 [自检说明](firmware/app/bringup/README.md) 与 [串口记录](traces/board-bringup/README.md)。

### 4. 执行端固件（ESP32 DevKit）

- 云台轨迹控制与安全保护：[esp32/gimbal_control/README.md](esp32/gimbal_control/README.md)
- ST7796S 彩屏等温线与热场演示：[esp32/tft_isotherm_demo/README.md](esp32/tft_isotherm_demo/README.md)

---

## 仓库结构

```text
Thermo_Owl/
├── firmware/       # BearPi-HM Nano (Hi3861) C 固件：board / drivers / core / runtime / ads / signal / history / render
├── esp32/          # ESP32 外设端工程：彩屏等温线渲染、GD60914F、双轴 SG90 云台控制
├── contracts/      # MQTT v1 跨端数据契约（JSON Schema、样例与语义校验器）
├── server/         # FastAPI 服务端、SQLite 持久化、MQTT 接入、云台桥接与 AI 安全代理
├── web/            # OwlLAB Vue 3 + Vite 工作台
├── config/         # 集中算法默认参数（thermo_owl_config.h）与 MQTT 配置模板
├── experiments/    # 调度对照实验配置、分析脚本与实验报告
├── scripts/        # Windows 构建、测试与实验批处理脚本
├── tests/          # 主机侧 C 单元测试、回放验证与回归夹具
├── traces/         # 上板实测原始记录、串口日志与演示截图
└── docs/           # 系统设计文档、结构图纸、接线图、品牌素材与展示资源
```

各子目录说明：[firmware](firmware/README.md) · [esp32](esp32/README.md) · [contracts/v1](contracts/v1/README.md) · [server](server/README.md) · [web](web/README.md) · [tests](tests/README.md) · [experiments](experiments/README.md) · [docs](docs/README.md)

---

## 文档中心

| 文档 | 说明 |
| :--- | :--- |
| [设计方案](docs/设计方案.md) | 系统需求、设备清单、双板接线规划、交互流程与验收顺序 |
| [技术说明](docs/技术说明.md) | 接口约定、信号处理、调度策略、几何标定与实验约束 |
| [项目结构设计](docs/项目结构设计.md) | 代码目录归属、九线程写入权限、三条关键路径与实施顺序 |
| [项目总体设计](docs/项目总体设计.md) | 软件分层、数据流、资源预算与里程碑口径 |
| [双板通信与执行方案](docs/design_system/双板通信与执行方案.md) | ESP32 接线、UART 实测避坑要点、COBS 协议草案与运动保护 |
| [接线图与上电自查](docs/wiring/README.md) | 整机双板 + 面包板 SVG 接线图、配电规范与上电检查表 |
| [品牌标识使用规范](docs/design_system/品牌标识使用规范.md) | 项目总标识、产品标识素材与文档排版规范 |
| [开发任务与验收清单](TODO.md) | 按阶段组织的开发进度与验收记录 |
| [开发与交付规范](AGENTS.md) | 分支策略、中文提交规范、PR 模板与审核合并要求 |

其他专题文档已按主题归档至 `docs/design_calculate/`（ADS 调度算法、M2 架构与实验方案）、`docs/design_housing/`（V2.9 全套结构图纸、采购清单与装配试制手册）与 `docs/design_system/`（多线程框架、接口规范与服务端存储设计）。

---

<div align="center">
<sub>Thermo_Owl · 双板嵌入式环境监测与空间热场扫描系统</sub>
</div>

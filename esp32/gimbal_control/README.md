# ESP32 双轴 SG90 云台控制与安全保护

本目录实现 ESP32 侧的双轴 SG90 云台控制工程：

- `gimbal_controller.{h,c}`：与硬件无关的纯 C 控制器，包含角度/脉宽双向校验与硬护栏（`500~2500 us`）、未标定禁动、`cal_id` 匹配、单点在途保护、同会话序号去重、双轴同步三次曲线轨迹、长延迟重规划、`STOP` 撤销代次与失联看门狗。
- `gimbal_config.h`：引脚（Pan=`GPIO13`、Tilt=`GPIO14`、TFT `CS=GPIO5` 上电拉高）、PWM 频率（`50 Hz`）与安全策略宏（默认 `OWL_GIMBAL_SAFE_HOLD=0`，安全态撤去 PWM 释放力矩）。
- `gimbal_control.ino`：基于 `ESP32Servo 3.2.1` 的串口标定与单点运动演示入口（`115200 8N1`）。

> 安全提醒：**必须使用独立 5V 稳压电源给两路 SG90 供电**（按堵转电流核算容量），并与 ESP32 共地；严禁将外部 5V 正极与 USB 电源正极直接并联，也严禁在未确认机械间隙前执行全量程扫动。

## 开发环境

- Windows Arduino IDE（`esp32:esp32:esp32`，已测试 `arduino-esp32 4.0.0`）
- 第三方库：`ESP32Servo 3.2.1`

## 接线表

| 信号 | ESP32 引脚 | 说明 |
|---|---|---|
| Pan（水平）信号 | `GPIO13` | 3.3V PWM，避开彩屏 SPI 引脚 |
| Tilt（俯仰）信号 | `GPIO14` | 3.3V PWM，避开彩屏 SPI 引脚 |
| TFT `LCD_CS` | `GPIO5` | 上电软件拉高，防止彩屏误响应 |
| 舵机 VCC / GND | 独立 5V / GND | 与 ESP32 `GND` 共地，禁止接 ESP32 3V3 |

## 串口标定与测试指令（115200 8N1）

上电默认处于 **未标定、无 PWM** 安全状态，所有 `MOVE`/`STEP` 都会被拒绝。

- `STATUS`：查看状态、标定版本、当前指令角度与脉宽
- `CAL 1 -30 30 -20 20`：下发标定包（`cal_id` 与两轴软限位角度）
- `STEP pan 2.0` / `STEP tilt -2.0`：小步微调（单步限制 `|delta| <= 5.0°`），用于安全核对中心与端点
- `MOVE 10 1 1 15 -10`：执行一次同步三次轨迹运动，到位稳定后输出 `SETTLED`
- `HB`：刷新失联看门狗心跳（默认超时 `5000 ms`，超时后自动撤去 PWM，心跳**不会**自动恢复运动）
- `STOP 10`：立即撤去 PWM 并撤销扫描代次 `10`（拒绝该代次的迟到 `MOVE`）

## 编译验证（不写入仓库产物）

```powershell
& "D:\Arduino\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" `
  --config-file "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml" `
  compile --fqbn esp32:esp32:esp32 `
  --build-path "$env:TEMP\thermo_gimbal_build" `
  --output-dir "$env:TEMP\thermo_gimbal_out" `
  esp32/gimbal_control
```

## 主机测试

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/gimbal_control tests/host/gimbal_controller_test.c esp32/gimbal_control/gimbal_controller.c -lm -o "$env:TEMP\gimbal_controller_test.exe"
& "$env:TEMP\gimbal_controller_test.exe"
```

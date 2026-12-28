# ESP32 双轴 SG90 云台控制与安全保护

本目录实现 ESP32 侧的双轴 SG90 云台控制工程：

- `gimbal_controller.{h,c}`：与硬件无关的纯 C 控制器，区分 `UNCONFIGURED` / `BENCH_REF` / `CALIBRATED` 三种模式；包含角度/脉宽双向校验与硬护栏（`500~2500 us`）、`cal_id` 匹配、单点在途保护、严格单调会话与序号防重放、多代次 `STOP` 永久撤销（满 16 条抬升 `cancelled_scan_floor`）、所有 PWM 启用态（含 `SETTLED`）统一失联看门狗、撤脉冲后清除 `position_known` 与 `armed` 标志、双轴同步三次轨迹及长延迟重规划。
- `gimbal_cli.{h,c}`：严格串口命令解析器（整行校验、拒绝非数字/尾随字符/`nan`/`inf`/超长截断前缀、限制单次循环处理预算为 `64` 字节）。
- `gimbal_config.h`：引脚（Pan=`GPIO13`、Tilt=`GPIO14`、TFT `CS=GPIO5` 上电拉高）、PWM 频率（`50 Hz`）与安全策略宏（默认 `OWL_GIMBAL_SAFE_HOLD=0`，安全态撤去 PWM 释放力矩）。
- `gimbal_control.ino`：基于 `ESP32Servo 3.2.1` 的串口标定与单点运动演示入口（`115200 8N1`）。

> 安全提醒：
> - **必须使用独立 5V 稳压电源给两路 SG90 供电**（按堵转电流核算容量），并与 ESP32 共地；严禁将外部 5V 正极与 USB 电源正极直接并联。
> - **位置不确定性**：SG90 无编码器，上电、`STOP`、失联超时撤去 PWM 释放力矩后，物理轴可能被外力或重力带动，因此 `position_known` 会清零；重新授权（`ARM`）后需先确认机械间隙无干涉。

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

完整接线示意图与上电前自查见 [ESP32 彩屏与双轴云台接线图](../../docs/wiring/README.md)。

## 串口标定与测试指令（115200 8N1）

上电默认处于 **`UNCONFIGURED`、未授权（`armed=0`）、无 PWM** 安全状态。

- `STATUS`：查看模式、状态、授权、PWM、`position_known`、会话与脉宽
- `BENCH -30 30 -20 20`：加载台架参考范围（`BENCH_REF` 模式，**禁止实扫 `scan_id != 0`**）
- `CAL <cal_id> <pan_min> <pan_max> <pan_center_us> <pan_dir> <tilt_min> <tilt_max> <tilt_center_us> <tilt_dir> VERIFIED`：加载经实物核验的标定参数（缺少末尾 `VERIFIED` 会被拒绝）
- `ARM <session_id>`：递增会话号并重新授权（`session_id` 必须严格大于上次会话，且**不会**清除已撤销的 `scan_id`；运动中或 PWM 启用态切换会话会被拒绝，必须先 `STOP` 撤去 PWM）
- `STEP pan 2.0` / `STEP tilt -2.0`：小步微调（单步限制 `|delta| <= 5.0°`），用于安全核对中心与端点
- `MOVE <session_id> <cal_id> <scan_id> <point_id> <seq> <pan_deg> <tilt_deg>`：显式携带会话与标定版本执行同步三次轨迹运动（`BENCH_REF` 模式禁止普通 `MOVE`），到位稳定后输出 `SETTLED`
- `HB`：刷新失联看门狗心跳（默认 `5000 ms`；含 `SETTLED` 在内的所有输出启用态超时后均会撤去 PWM 并取消授权，心跳**不会**自动恢复）
- `STOP [scan_id]`：立即撤去 PWM、取消授权并永久撤销对应扫描代次

> 文本串口仅限**人工台架调试**，禁止作为自动扫描链路；正式双板联调须使用带真实会话/标定版本的二进制协议（COBS + CRC16）。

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
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/gimbal_control tests/host/gimbal_controller_test.c esp32/gimbal_control/gimbal_controller.c esp32/gimbal_control/gimbal_cli.c -lm -o "$env:TEMP\gimbal_controller_test.exe"
& "$env:TEMP\gimbal_controller_test.exe"
```

## 实测记录

- [2026-12-28 台架小步、急停与到位失联实测](../../traces/esp32-gimbal/README.md)（`ESP32-D0WD-V3 rev v3.1`，`115200 8N1`）。

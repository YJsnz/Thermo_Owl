# ESP32 地面激光扫描与彩屏进度演示

在红外测温探头安装前，使用常亮激光头代替探头，在 ESP32 上联动 **双轴 SG90 云台** 与 **3.5" ST7796S SPI 彩屏**：

- `ground_scan.{h,c}`：纯 C 地面几何逆解与 6×6 蛇形路径规划（默认启动参数为当前实测标定：`H=75 cm`，前方 `y=50~150 cm`，左右 `x=-50~+50 cm`，`tilt_ref=35°`，标准 `1m × 1m` 共 `36` 点），逐点检查舵机软硬限位，越界点标红显示 `OOB`。
- `square_smooth.{h,c}`：纯 C 画正方形轨迹（`APPROACH`/`RETURN_CENTER` 用五次曲线 `10u³-15u⁴+6u⁵`；`EDGE` 用短加减速 + 中段匀速梯形速度 `TrapProfile`，默认参考角速度 `95°/s`（非实测恒速上限），两轴等比例联合限幅 `max_step_us=25`，运动期 `deadband=0` 避开模拟 SG90 静摩擦死区，转角锁定停留 `250ms`）。
- ESP32 双核解耦：Core 0 独立任务 `tftSquareTask` 仅读取带代际号隔离的自包含快照绘制轨迹与卡片（`STOP`/超时立即递增代际号使旧快照失效，避免覆盖停止界面）；Core 1 运行名义 `50Hz` 舵机插值并输出 `ticks / max_dt_us / overruns` 抖动遥测。
- 交互式串口控制台：可使用 [gimbal_console.ps1](../../tools/gimbal_console.ps1)（`-Port COM9`），内置 `1.5s` 自动 `PING` 保活、自动同步递增 `ARM` 会话号及 `init / rearm / h / g / sq / spd / s / q` 快捷指令。
- 后续拓展规划：待接入 MPU6050 等 IMU 后，可增加前馈 + 陀螺仪阻尼 PID、I²C 优先级继承实验与事件驱动静止检测。
- `demo_guard.{h,c}`：纯 C 模式互斥状态机、串口非法字符/NUL 拒绝、严格 `double`/`uint32_t` 范围校验与无符号防溢出看门狗。
- `laser_scan_demo.ino`：集成 `LovyanGFX` + `ESP32Servo` + `gimbal_controller`，彩屏实时绘制 6×6 网格或正方形轨迹。**注意：屏幕显示为目标计算值，并非光学/编码器真实位置反馈。**
- 激光头接线（KY-008 三针款）：`S` 接独立 `+5V`（或 ESP32 `5V/VIN`）、`-` 接 `GND`、中间脚悬空不接。接线复用 [ESP32 彩屏与双轴云台接线图](../../docs/wiring/README.md)。

> **激光安全说明**：本演示采用常亮激光，**`START`/`CORNERS` 完成、`STOP`、看门狗超时与板载 `BOOT`（GPIO 0）按键仅撤去舵机 PWM 并解除授权（`armed=0`），`SQUARE` 自然完成后平滑回原点保持力矩并受 `5s` 外部心跳看门狗监督（断联满 `5s` 自动撤 PWM 并解除授权）；上述行为均不会熄灭激光**。实物演示必须使用独立物理断电开关、封闭受控区域与眼部防护，**切勿将激光直射眼睛**。

## 依赖版本
- `esp32:esp32`：`4.0.0`
- `LovyanGFX`：`1.3.2`
- `ESP32Servo`：`3.2.1`

## 串口指令（115200 8N1）

上电默认处于 **未标定、未授权、无 PWM** 安全状态，不会自动动舵机。运行中（`SCAN` / `SQUARE` / `HOME` / `GOTO` 移动期）仅允许 `HELP`、`STATUS`、`PING`、`STOP`，其余命令一律返回 `ERR BUSY`。**`START`/`CORNERS` 完成后、`STOP` 或看门狗超时后均撤去 PWM 并解除授权，需重新 `ARM <session>`；`SQUARE` 自然完成后自动平滑回原点 `(0,0)` 并保持力矩（仍受 `5s` 外部心跳看门狗监督，断联满 `5s` 自动撤 PWM 并解除授权）。**

1. `CAL_DEFAULT VERIFIED`：加载实测校准默认参数（`pan_dir=-1`、`tilt_dir=-1`、`pan_center_us=1350`、`tilt_center_us=800`、`tilt_ref=35°`、`y=50..150cm`、`x=±50cm`，`Pan -75°~+70°`、`Tilt -130°~+30°`，`watchdog_ms=5000`，`clearance_verified=1`）
2. `ARM <session>`：授权严格递增的非零会话号
3. `PING`：心跳保活（运动与保持期间须每 `<5s` 发送一次；内部点位推进不续期，超时停止舵机并解除授权，迟到的 `PING` 不会恢复运动）
4. `FLIP pan` / `FLIP tilt`：仅 `IDLE` 时允许，翻转水平或俯仰方向（受限位拒绝时保持原方向不变）
5. `HOME` / `GOTO <pan_deg> <tilt_deg>`：平滑回原点（`0, 0`）或直达指定角度并保持力矩（受 `5s` 看门狗/`PING` 监督，`STOP` 或超时自动释放 PWM）
6. `AIM <pan_deg> <tilt_deg>`：仅 `IDLE` 且已授权时允许，可打断当前 `AIM`/`GOTO` 的低延迟实时瞄准指令（供 Web 控制台摇杆/拖拽使用，不续期外部 `5s` 看门狗，仍受软硬限位、`STOP` 与 `BOOT` 保护）
7. `SQHOMOG <tref> <h0..h7>` / `SQHOMOG CLEAR`：下发 `3×3` 射线-平面单应矩阵（由 Web 标定台按 4+1 标定点求解，逐格预检 `[0,1]^2` 限位），生效后 `SQUARE`、`CORNERS` 与 `START` 均按透视校正模型运行
8. `SQCORNERS <p0 t0..p3 t3>` / `SQCORNERS CLEAR`：直接下发 4 个顺时针角点角度（作为单应矩阵的轻量备用模式）
9. `CORNERS`：先走 5 点（近左 → 近右 → 远右 → 远左 → 中心），用激光光斑校准地面区域
10. `START`：启动 6×6 蛇形扫描，完成后自动撤去 PWM 释放力矩
11. `SQUARE [laps]`：启动 **梯形速度画正方形演示**（`laps=1..5`，默认 `1`），完成后平滑回原点保持
12. `SQSPEED <20..120>`：设置 `SQUARE` 参考角速度（默认 `95 deg/s`）
13. `STOP`：立即撤去舵机 PWM 并取消当前运动（不等于激光断电）
14. `GEOM <H_cm> <y_near_cm> <y_far_cm> <x_half_cm> <tilt_ref_deg> <rows> <cols>`：仅 `IDLE` 时允许，按实测高度与范围调整几何

## 实测证据
新版失联停止和 BOOT 按键保持停止尚待实物复验；原始串口日志待归档。BOOT 按键保持按下时拒绝新的授权与运动，释放后需重新授权。板载按键为软件停止，不是独立硬件急停。

## 编译与主机测试

```powershell
# 主机测试（入口停止回归使用无硬件模拟，需 Python 3 和 gcc/g++）
python -B tests/host/laser_demo_stop_test.py
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/laser_scan_demo tests/host/demo_guard_test.c esp32/laser_scan_demo/demo_guard.c esp32/laser_scan_demo/ground_scan.c esp32/laser_scan_demo/gimbal_controller.c -lm -o "$env:TEMP\demo_guard_test.exe"
& "$env:TEMP\demo_guard_test.exe"
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/laser_scan_demo tests/host/ground_scan_test.c esp32/laser_scan_demo/ground_scan.c esp32/laser_scan_demo/gimbal_controller.c -lm -o "$env:TEMP\ground_scan_test.exe"
& "$env:TEMP\ground_scan_test.exe"
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/laser_scan_demo tests/host/square_smooth_test.c esp32/laser_scan_demo/square_smooth.c esp32/laser_scan_demo/ground_scan.c esp32/laser_scan_demo/gimbal_controller.c -lm -o "$env:TEMP\square_smooth_test.exe"
& "$env:TEMP\square_smooth_test.exe"

# ESP32 编译验证
& "D:\Arduino\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" `
  --config-file "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml" `
  compile --jobs 1 --fqbn esp32:esp32:esp32 `
  --build-path "D:\thermo_laser_build" `
  esp32/laser_scan_demo
```

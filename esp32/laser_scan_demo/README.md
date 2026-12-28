# ESP32 1m×1m 地面激光扫描与彩屏进度演示

在红外测温探头安装前，使用常亮激光头代替探头，在 ESP32 上联动 **双轴 SG90 云台** 与 **3.5" ST7796S SPI 彩屏**：

- `ground_scan.{h,c}`：纯 C 地面几何逆解与 6×6 蛇形路径规划（默认云台高 `75 cm`，前方 `y=30~130 cm`，左右 `x=-50~+50 cm`，共 `36` 点），逐点检查舵机软硬限位，越界点标红显示 `OOB`。
- `laser_scan_demo.ino`：集成 `LovyanGFX` + `ESP32Servo 3.2.1` + `gimbal_controller`，彩屏实时绘制 6×6 网格（灰=待扫、橙=移动中、绿=已完成、红=越界）、百分比进度条、地面坐标 `(X, Y cm)` 与当前 `Pan/Tilt` 角度。
- 激光头接线（KY-008 三针款）：`S` 接独立 `+5V`（或 ESP32 `5V/VIN`）、`-` 接 `GND`、中间脚悬空不接，**切勿将激光直射眼睛**。接线复用 [ESP32 彩屏与双轴云台接线图](../../docs/wiring/README.md)。

## 串口指令（115200 8N1）

上电默认处于 **未标定、未授权、无 PWM** 安全状态，不会自动动舵机。

1. `CAL_DEFAULT VERIFIED`：加载实测校准默认参数（`pan_dir=-1`、`tilt_dir=-1`、`pan_center_us=1350`、`tilt_ref=105°`、`y=40..160cm`、`x=±65cm`，`Pan -75°~+70°`、`Tilt -60°~+95°`，`clearance_verified=1`）
2. `ARM 1`：授权会话 1
3. `FLIP pan` / `FLIP tilt`：若实测水平或俯仰运动方向相反，可原地翻转方向（仅扫描停止时允许）
4. `CORNERS`：先走 5 点（近左 → 近右 → 远右 → 远左 → 中心），用激光光斑校准地面 1m×1m 方框
5. `START`：启动 6×6 蛇形扫描，完成后自动撤去 PWM 释放力矩
6. `SQUARE [laps]`：启动 **去抖动平滑画正方形终极演示**（`laps=1..5`，默认 `1`），采用余弦 S 曲线速度规划 + 地面透视逆解 + `EMA=0.35` 低通滤波 + `2 us` 死区滞回 + 四角锁定停留，彩屏实时绘制绿色轨迹与激光光点
7. `STOP`：随时急停，立即撤去 PWM 并取消当前扫描
8. `GEOM <H_cm> <y_near_cm> <y_far_cm> <x_half_cm> <tilt_ref_deg> <rows> <cols>`：按实测高度与范围调整几何

## 编译与主机测试

```powershell
# 主机测试
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/laser_scan_demo tests/host/ground_scan_test.c esp32/laser_scan_demo/ground_scan.c esp32/laser_scan_demo/gimbal_controller.c -lm -o "$env:TEMP\ground_scan_test.exe"
& "$env:TEMP\ground_scan_test.exe"

# ESP32 编译验证
& "D:\Arduino\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" `
  --config-file "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml" `
  compile --fqbn esp32:esp32:esp32 `
  --build-path "$env:TEMP\thermo_laser_build" `
  --output-dir "$env:TEMP\thermo_laser_out" `
  esp32/laser_scan_demo
```

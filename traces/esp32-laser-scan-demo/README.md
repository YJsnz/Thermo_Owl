# ESP32 激光地面扫描与平滑画正方形实测记录

本目录归档 **PR #10 最新版（`9ceb5f2`）** `esp32/laser_scan_demo` 的真实硬件编译、烧录与串口安全保护验证日志（[serial.log](./serial.log)）。

## 测试环境
- **开发板**：`ESP32-D0WD-V3 (rev v3.1)`，MAC `b4:bf:e9:dd:e6:b0`，串口 `COM9`（`115200 8N1`）
- **工具链与依赖**：`arduino-esp32 4.0.0`、`LovyanGFX 1.3.2`、`ESP32Servo 3.2.1`
- **固件大小**：Flash `390675 bytes (29%)` / `1310720 bytes`，RAM `29216 bytes (8%)` / `327680 bytes`（`Hash of data verified`）
- **供电**：舵机独立 5V 电源与 ESP32 共地；常亮 KY-008 激光头由外部电源人工控制

## 已验证项目
1. **安全启动基线**：`STATUS mode=IDLE cal=0 armed=0 pwm=0 done=0/36 oob=0`
2. **严格输入校验**：`GEOM 75 40 160 65 105 258 6` 与 `GEOM 1e20 40 160 65 105 6 6` 均返回 `ERR GEOM invalid`
3. **平滑画正方形 + 心跳保活 + 忙状态互斥**：
   - `CAL_DEFAULT VERIFIED`（`watchdog_ms=5000`）→ `ARM 1` → `SQUARE 1`（每 `1.5s` 发送 `PING` → `OK PONG`）
   - 运动途中发送 `GEOM` 返回 `ERR BUSY stop active mode first`
   - 完整绘制 4 条边后返回 `SQUARE_DONE laps=1`
4. **失联看门狗保护**：
   - `ARM 2` → `SQUARE 1` 后不再发送 `PING`
   - 约 `5s` 后自动触发 `FAULT WATCHDOG_TIMEOUT pwm=0 armed=0`
   - 随后补发迟到 `PING`，`STATUS` 仍保持 `mode=IDLE cal=1 armed=0 pwm=0`（不会自动恢复运动）

## 未验证范围
- 本日志不包含独立硬件急停/物理激光断电测试（常亮激光必须依赖外部物理断电开关与封闭受控区域）。
- 屏幕轨迹为目标计算值，无光学/编码器真实位置反馈。
- 双板 UART 通信、BearPi OLED 并行与真实红外测温暂未接入。

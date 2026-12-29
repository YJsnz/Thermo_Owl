# ESP32 双轴 SG90 云台实测记录

## 2026-12-28 · ESP32-D0WD-V3 (rev v3.1)

- **固件与环境**：`feat/esp32-gimbal`（代码提交 `13aec21`），`arduino-esp32 4.0.0`，`ESP32Servo 3.2.1`，`arduino-cli` 编译烧录至 `COM9` 并通过校验（`Hash of data verified`）。
- **接线与供电**：Pan=`GPIO13`，Tilt=`GPIO14`，TFT `LCD_CS=GPIO5`（上电拉高）；两路舵机使用独立 5V 电源供电并与 ESP32 共地，正极未并联。接线图见 [docs/wiring/README.md](../../docs/wiring/README.md)。
- **串口实测日志**：[serial.log](serial.log)（`115200 8N1`）。

### 已验证项

1. **开机安全基线**：上电默认 `mode=UNCONFIGURED`、`armed=0`、`pwm=0`、`pos_known=0`，未标定 `MOVE` 返回 `ERR MOVE code=-2`。
2. **台架模式约束**：`BENCH -30 30 -20 20` + `ARM 1` 后，普通 `MOVE` 返回 `ERR MOVE bench_step_only`，`STEP pan 6.0` 返回 `ERR STEP exceeds_5deg`。
3. **双轴小步同步与到位**：`STEP pan 5.0` → `STEP pan -5.0` → `STEP tilt 5.0` → `STEP tilt -5.0` 均按预期返回 `SETTLED`。用户现场确认先水平来回 5°、再俯仰来回 5°，全程平稳、无卡顿/干涉/发烫。
4. **`STOP` 与到位后失联保护**：`STOP` 立即撤去 PWM 并取消授权（`pwm=0`、`armed=0`、`pos_known=0`）；重新 `ARM 2` + `STEP pan 2.0` 到位后静默等待 `5.5 s` 无心跳，状态自动转入 `FAULT_TIMEOUT`（`pwm=0`、`armed=0`、`pos_known=0`），随后发送 `HB` 仍保持故障安全态不自动恢复。

## 验证边界

本次仅完成台架小步（`±5°`）运动、急停与失联保护实测。尚未用逻辑分析仪测量实际 PWM 周期/脉宽步长，尚未标定两轴完整物理端点和双向回差，也尚未与彩屏刷新或双板 UART 协议并行联调。`TODO.md` 中相关验收项保持未勾选。

# 双板整机联调实测记录

## 硬件与连接基线
- **BearPi-HM Nano（新板）**：`COM13` @ `115200 8N1`，SDK 提交 `275854412f9d3f1b8fae62aeef25b81095b449ac`
  - `SSD1309 OLED`（4 针 I²C，`0x3C`）：`IO00 (SDA)`、`IO01 (SCL)`，上排红轨 `3.3V`
  - `BH1750`（I²C1 共线，`ADDR` 悬空 `0x23`）：`IO00 (SDA)`、`IO01 (SCL)`，上排红轨 `3.3V`
  - `DHT11`（3 针模块）：`IO07 (DATA)`，上排红轨 `3.3V`
  - 板载 `F1 / F2` 按键：`IO11 / IO12`
  - `UART1`：`IO06 (TX)` → ESP32 `D26 (RX)`，`IO05 (RX)` ← ESP32 `D27 (TX)`
- **ESP32-D0WD-V3**：`COM12` @ `115200 8N1`，Arduino-ESP32 `4.0.0`
  - `3.5" ST7796S SPI` 彩屏：`SPI3`（`D18/D23/D19/D5/D16/D17`），中区第 5 列 `3.3V`
  - `GD60914F` 红外（I²C，`0x18`，`20 kHz`）：`D21 (SDA)`、`D22 (SCL)`，中区第 5 列 `3.3V`
  - 双轴 `SG90` 云台：`Pan = D13`、`Tilt = D14`，`HW-131` 独立 `+5V`（下排红轨）与全系统共地
  - `UART2`：`D26 (RX, GPIO_FLOATING)`、`D27 (TX)`，`115200 8N1`

## 实测结果
1. **BearPi 新板基线与按键**：原厂上电引导正常，无 `errno=0x3611/0x3612` 报错；`bringup` 心跳复位归零，`F1 / F2` 各捕获完整按下与松开事件。
2. **BearPi 环境采集与 OLED**：
   - `oled=OK`（`0x3C` 亮屏并随实时样本刷新曲线）
   - `bh=0`（`0x23`，`102~103 lux`）
   - `dht=0`、`flags=0x0`（合体实测 `T=23.70~23.80°C`、`RH=10%`；此前独立测试 `T=26.70°C`、`RH=33~36%`）
3. **ESP32 外设与双轴云台**：
   - 3.5" ST7796S 彩屏画面显示正常
   - GD60914F（`D21/D22`）连续稳定返回 `25.6~27.5°C`，无 I²C 报错
   - 双轴 SG90 云台安全小角度测试（`HOME → Pan ±15° → Tilt ±10° → HOME → STOP`）全部返回 `OK`，两轴顺滑转动，结束自动撤去 PWM（`armed=0 pwm=0`）
4. **双板 UART 115200 8N1 双向互通（整机合体）**：
   - 小熊派发送：`PING 6 T=23.70 RH=10 LUX=103` → ESP32 接收并回复：`PONG 6 IR=27.4 OK` → 小熊派接收确认
   - 小熊派发送：`PING 8 T=23.80 RH=10 LUX=102` → ESP32 接收并回复：`PONG 8 IR=27.5 OK` → 小熊派接收确认

## 关键排障记录
1. **Hi3861 `DHT11` 时序差异**：
   - Hi3861 上 `hi_get_us()` 走粗糙 `clock_gettime`，`mcycle` 未走计数，改用 `osKernelGetTickCount()`（ms）+ 原生 `LOS_GetCpuCycle()`（40 MHz `g_osSysClock`）并配合 `osDelay(+1 tick)` 对齐新 tick 起点、`IoSetPull` 初始化单次配置与 `hi_int_lock()` 屏蔽 Wi-Fi 硬件中断。
   - 波形实测 `rl=79 µs`、`rh=81 µs`、`bl=50..58 µs`、`1` 位 `63..64 µs`、`0` 位 `14..18 µs`（因 `LOS_GetCpuCycle` 单次轮询约 `3.7 µs` 偏移）。将 `DHT11_BIT_ZERO_MIN_US` 从 `16u` 调整为 `10u` 后，`dht=0` 稳定读出有效帧。
2. **Hi3861 `IO06` 启动模式冲突**：
   - `ESP32 Serial2` 默认启用 `D26 (RX)` 内部上拉，导致小熊派 `IO06` 复位采样为高电平而误入 `JTAG_MODE`（`POW` 灯亮但 `UART0` 无输出、无法烧录）。
   - 在 ESP32 `Serial2.begin(...)` 后立即执行 `gpio_set_pull_mode(GPIO_NUM_26, GPIO_FLOATING)` 后彻底恢复，不拔线即可正常复位并双向通信。
3. **830 孔面包板电源轨中间隔断**：
   - 实测所用面包板电源轨在第 30 列附近断开，`HW-131` 插第 1 列无法给第 37 列舵机供电；移至同半区后两轴云台立即正常运动。

# esp32/tft_console

ESP32 统一彩屏控制台固件（3.5" `ST7796S` 480×320 + `GD60914F` 红外 + `UART2` 通信）。

## 接线约束
- **3.5" ST7796S (`SPI3_HOST`)**：`SCLK=18, MOSI=23, MISO=19, CS=5, DC=16, RST=17`。
- **GD60914F 红外（I²C `0x18`, `20 kHz`）**：`SDA=D21, SCL=D22`。
- **UART2（`115200 8N1`）**：`RX=D26, TX=D27`。初始化后立即调用 `gpio_set_pull_mode(GPIO_NUM_26, GPIO_FLOATING)`，避免上拉小熊派 `IO06` 导致复位误入 JTAG 模式。
- 本固件不启用舵机 PWM，避免未标定阶段意外运动。

## 显示模式
1. **待机融合页（`OWL_TFT_MODE_STANDBY`，默认）**：大字实时红外点测、`PAN/TILT` 角度、小熊派空气 `T / RH / LUX` 卡片、标定与启扫状态条（未标定时锁定显示 `UNCALIBRATED - SCAN LOCKED`）。
2. **热场地图页（`OWL_TFT_MODE_HEATMAP`）**：左侧 `384×292` 分块绘制 `HEAT / LINES / DIFF / CONF / RISK` 五图层，右侧 `96×292` 色标条与 `MAX / MIN / AIR / COV` 数值卡。

## 串口命令（USB `Serial` 与 `Serial2` 通用，严格校验、超长行整行丢弃）
- `PING <seq> T=<t> RH=<rh> LUX=<lux>`：定点数严格校验物理范围（`T ∈ [-50.0, 125.0]`, `RH ∈ [0, 100]`, `LUX ∈ [0, 100000]`）；仅 `Serial2` 刷新 UART 在线心跳并回复 `PONG <seq> IR=<ir> OK|ERR`；超时 `5000 ms` 自动失效过期环境值。
- `LAYER <0..4>` / `NEXT`：切换 5 图层（严格拒绝越界或尾随垃圾字符）。
- `CAL <id>` / `UNCAL`：设置（正整数 `cal_id`）/清除标定状态（`UNCAL` 立即清除 `scan_active`）。
- `START` / `STOP` / `STANDBY`：`START` 仅进入等待实测数据状态（不伪造热场）；未标定时锁定拒绝。
- `DEMO`：显式模拟热场预览，顶部与侧栏醒目标注 `SIM`，并使用实际有效点/覆盖单元计算 `MAX / MIN / COV / PRG`；无附加图层数据时图例显示 `NO DATA`。

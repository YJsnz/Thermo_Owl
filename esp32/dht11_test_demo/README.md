# ESP32 DHT11 实测与彩屏曲线演示

用于在小熊派 Hi3861 到货前，先在 **ESP32** 上实测验证平台无关纯 C 驱动 [`firmware/drivers/dht11.{h,c}`](../../firmware/drivers/dht11.h)。

> 目录内的 `dht11.{h,c}`、`sample.h`、`quality.h`、`panel_config.h` 与主源码保持一致，便于 Arduino IDE / `arduino-cli` 零额外路径参数直接编译。

## 接线表（推荐 `GPIO 25`）

完整接线图见 [docs/wiring/esp32_tft_dht11_wiring.jpg](../../docs/wiring/esp32_tft_dht11_wiring.jpg) 与 [接线图与上电自查](../../docs/wiring/README.md)。

| DHT11 引脚 | ESP32 引脚 | 说明 |
|---|---|---|
| `VCC` / `+` | `3V3` | **禁止将 5V 信号直接接入 ESP32 GPIO** |
| `GND` / `-` | `GND` | 共地 |
| `DATA` / `OUT` | `GPIO 25` | 避开 SPI 彩屏 (`5/16/17/18/19/23`) 与舵机 (`13/14`) |

- **3 针模块**：通常已板载 10kΩ 上拉电阻，直接接 `3V3 / GND / GPIO 25` 即可。
- **4 针裸片**：从正面（网格面朝自己）左到右为 `1:VCC`、`2:DATA`、`3:NC`、`4:GND`；`VCC` 与 `DATA` 之间需接一只 `4.7kΩ–10kΩ` 上拉电阻。
- **临时无空闲 `3V3`/`GND` 排针时的直插测试法**（当前 `dht11_hal_config.h` 已默认启用）：
  - `DHT11 VCC / +` → **`D26`**（`GPIO26` 输出 3.3V）
  - `DHT11 DATA / OUT / S` → **`D25`**（`GPIO25` 数据）
  - `DHT11 GND / -` → **`D27`**（`GPIO27` 输出 0V）
  - 接线前务必核对模块丝印顺序！此接法**仅限 DHT11 等 `<5 mA` 微电流传感器**，严禁用于彩屏或舵机。正式接入硬件 `3V3`/`GND` 后将 `OWL_DHT11_VCC_PIN` 与 `OWL_DHT11_GND_PIN` 改为 `-1`。

## 串口输出（115200 8N1）

```text
DHT11 seq=1 t_ms=1022 status=OK T=24.6C RH=58% dew=15.8C raw=3A,03,18,06,5B flags=0x0 ok=1 to=0 ck=0
DHT11 seq=2 t_ms=4022 status=TIMEOUT flags=0x5 raw=00,00,00,00,00 ok=1 to=1 ck=0 rg=0
```

## 迁移到小熊派（Hi3861）

无需修改 `dht11.h` 或 `dht11.c`，只需在 `firmware/board/` 提供 5 个回调并传入 `OwlDht11Init()`：
- `set_output_low` / `set_input_pullup` / `read_pin` → `IoTGpioSetDir`、`IoTGpioSetOutputVal`、`IoTGpioGetInputVal`
- `delay_ms` → `osDelay` / `hi_udelay`
- `now_us` → `hi_get_us`

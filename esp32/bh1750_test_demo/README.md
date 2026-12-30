# ESP32 BH1750 光照实测与彩屏曲线演示

用于在小熊派 Hi3861 到货前，先在 **ESP32** 上实测验证平台无关纯 C 驱动 [`firmware/drivers/bh1750.{h,c}`](../../firmware/drivers/bh1750.h)。

> 目录内的 `bh1750.{h,c}`、`sample.h`、`quality.h`、`panel_config.h` 与主源码保持 SHA-256 一致，便于 Arduino IDE / `arduino-cli` 零额外路径参数直接编译。

## 接线表（默认 I²C：`D21 / D22`，临时直供 `D32 / D33`）

完整接线图见 [docs/wiring/esp32_tft_bh1750_wiring.jpg](../../docs/wiring/esp32_tft_bh1750_wiring.jpg) 与 [接线图与上电自查](../../docs/wiring/README.md)。

| BH1750 (GY-30/GY-302) | ESP32 引脚 | 说明 |
|---|---|---|
| `VCC` | `3V3`（台架临时可启用 `D32`） | 默认使用硬件 `3V3`；显式定义 `OWL_BH1750_BENCH_GPIO_POWER` 才启用 `D32` |
| `GND` | `GND`（台架临时可启用 `D33`） | 默认使用硬件 `GND`；显式定义 `OWL_BH1750_BENCH_GPIO_POWER` 才启用 `D33` |
| `SCL` | `D22`（GPIO22） | 默认硬件 I²C SCL |
| `SDA` | `D21`（GPIO21） | 默认硬件 I²C SDA |
| `ADDR` | 悬空 | 默认 7 位地址 `0x23`（接高为 `0x5C`，程序自动探测） |

- 完全避开 ST7796S 彩屏（`18/23/19/5/16/17`）、DHT11（`25/26/27`）与舵机（`13/14`）。
- 默认配置已切回硬件 `3V3`/`GND`（`OWL_BH1750_VCC_PIN=-1` / `OWL_BH1750_GND_PIN=-1`）；仅在电源排针已满且需临时台架直供时显式定义 `OWL_BH1750_BENCH_GPIO_POWER`。

## 串口输出（115200 8N1）

```text
BH1750 seq=1 t_ms=1205 addr=0x23 status=NORMAL lux=245 raw=0x0126 flags=0x0 ok=1 occ=0 sat=0 io=0
BH1750 seq=2 t_ms=2205 addr=0x23 status=OCCLUDED lux=0 raw=0x0000 flags=0x41 ok=1 occ=1 sat=0 io=0
```

## 迁移到小熊派（Hi3861）

无需修改 `bh1750.h` 或 `bh1750.c`，只需在 `firmware/board/` 提供 `i2c_write` 与 `i2c_read` 两个回调（对应 `IoTI2cWrite` / `IoTI2cRead`）并传入 `OwlBh1750Init()`。

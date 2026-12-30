# firmware/drivers

按器件拆分 SSD1309、DHT11、BH1750、GD60914F，通过 board 操作 BearPi 硬件。TFT 与 SG90 驱动由 [ESP32](../../esp32/README.md) 管理。

`ssd1309.c` 通过注入的 I²C 写入接口初始化屏幕，并比较前后帧，仅刷新变化页。写入失败时该页在下一次刷新中重传。实际接线与刷新验证见 [OLED 演示](../app/oled_demo/README.md)。

`dht11.c` 为平台无关的纯 C DHT11 单总线驱动，通过 `OwlDht11Hal` 注入 GPIO 方向/读写与微秒时钟，可直接用于 ESP32 实测与 BearPi-HM Nano（Hi3861）迁移。驱动强制遵守最小触发间隔（默认 2000 ms，下限 1500 ms），在 20 ms 启动低电平阶段通过 `delay_ms` 让出 CPU，逐阶段设超时，校验 5 字节和与物理范围；任何失败均输出 `OWL_INVALID | <错误位>`，合法 `0.00°C` 保留 `flags=0`。

`bh1750.c` 为平台无关的纯 C BH1750 光照传感器驱动，通过 `OwlBh1750Hal` 注入 I²C 读写回调，零厂商头文件依赖，可直接用于 ESP32 实测与 BearPi-HM Nano（Hi3861）迁移。驱动将命令与读取分离（180 ms 转换期间释放总线），以预定完成时刻 `start_ms + conv_ms` 作为测量时标，超过 `max_read_delay_ms`（默认 820 ms）判为 `OWL_STALE | OWL_TIMEOUT`；`MTreg` 仅允许空闲时修改，写失败置 `config_unknown` 并在后续 `Start()` 中自动重试完整重写恢复；默认保留真实 `0 lx`（`flags=0`），仅显式启用 `OwlBh1750SetOcclusionPolicy()` 时才标记 `OWL_OCCLUDED`。

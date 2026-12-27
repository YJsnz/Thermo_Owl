# ESP32 彩屏模拟热场实验

[预览](preview.png)由渲染代码在主机生成，使用帧号 9。颜色对应 20～32°C，白线间隔 2°C。

## 验证记录

- 主机测试通过，覆盖网格插值、温度边界、分块与整帧一致性以及等温线绘制（`esp32/tft_isotherm_demo/simulated_field.c` 与 `tft_isotherms.c`）。
- `arduino-cli` 对 `esp32:esp32:esp32`（`arduino-esp32 4.0.0` + `LovyanGFX`）编译 [ESP32 模拟等温线演示](../../esp32/tft_isotherm_demo/README.md) 通过。
- 此记录尚未确认彩屏运行本工程时的实际色序、方向、刷新效果、与小熊派 OLED 的双屏并行及独立供电表现。烧录上板后补充实测。

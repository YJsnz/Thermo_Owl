# ESP32 彩屏模拟热场实验

[预览](preview.png)由渲染代码在主机生成，使用帧号 9。颜色对应 20～32°C，白线间隔 2°C。

## 网格交接主机回放

本轮用 MinGW GCC 15.2 和 Python 3.12 生成预览。帧 9 的模拟计划已执行 487 / 651 点（整数显示 74%），斜线表示未覆盖或无效区域。field_grid_test 覆盖残缺输入、跨回绕版本、过时帧、重复帧、快照复制、上下方向和全缺测。tft_isotherms_test 覆盖 16 种等温线拓扑、两种中心判定、平边与极端温差，并对比整帧和 40 个分块的像素。

[驱动循环测试](../../tests/host/run_tft_loop.py)用主机模拟时钟和 LovyanGFX 接收端执行实际 .ino 中的 setup / loop。首次初始化故意失败，重试后在第 1 帧中途投递版本 7、8。记录 80 次 pushImage，前 40 块与模拟帧逐字节相同，后 40 块与版本 8 相同。计时回绕时仍遵守帧间隔。没有新帧时保留版本 8。

本轮未找到 Arduino ESP32 工具链，以下 Arduino 编译记录仅适用于 ae22ba9 的原演示。

## 原演示验证记录

- 主机测试通过，覆盖网格插值、温度边界、分块与整帧一致性以及等温线绘制（`esp32/tft_isotherm_demo/simulated_field.c` 与 `tft_isotherms.c`）。
- `arduino-cli` 对 `esp32:esp32:esp32`（`arduino-esp32 4.0.0` + `LovyanGFX`）编译 [ESP32 模拟等温线演示](../../esp32/tft_isotherm_demo/README.md) 通过。
- 此记录尚未确认彩屏运行本工程时的实际色序、方向、刷新效果、与小熊派 OLED 的双屏并行及独立供电表现。烧录上板后补充实测。

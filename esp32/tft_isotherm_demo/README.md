# ESP32 彩屏模拟热场与等温线演示

本目录归档 ESP32 侧的 `ST7796S`（480×320）彩屏显示演示工程，复用与主机测试完全相同的纯 C 渲染模块：

- `simulated_field.{h,c}`：在 31×21 网格上生成随帧号移动的模拟双热源，温度单位为 0.01°C（20.00～32.00°C）。
- `tft_isotherms.{h,c}`：按 `OWL_TFT_TILE_ROWS`（8 行）分块执行双线性插值并绘制 6 段热力渐变、2°C 白色等温线和右侧色标，输出大端 RGB565 像素。
- `panel_config.h`：封装已验证的 LovyanGFX 总线、引脚、色序、方向与刷新间隔宏。
- `tft_isotherm_demo.ino`：Arduino 入口，使用 `lgfx::swap565_t` 零拷贝接收大端 RGB565 图块并在块间调用 `yield()` 让出调度。

> 边界说明：本工程仅使用合成模拟数据用于彩屏验证，不代表实测表面温度，也不启用任何舵机 PWM 通道或双板 UART 通信。

## 开发环境

- Windows Arduino IDE（`esp32:esp32:esp32`，已测试 `arduino-esp32 4.0.0`）
- 第三方库：`LovyanGFX`（作者 `lovyan03`）
- 注意：`arduino-esp32 4.0.0` 中使用 `SPI3_HOST` 替代旧版 `VSPI_HOST`。

## 接线表（经典 ESP32）

| 彩屏 | ESP32 | 说明 |
|---|---|---|
| VCC | 3V3 或 5V/VIN | 接线前核对实物模块供电规格与背光电流 |
| GND | GND | 与小熊派及电源共地 |
| SCK | D18 | SPI 时钟 |
| SDI(MOSI) | D23 | SPI 数据输出 |
| SDO(MISO) | D19 | 仅读写需要时连接（`readable = false`） |
| LCD_CS | D5 | 片选，初始化前软件拉高 |
| LCD_RS | D16 | 数据/命令（`pin_dc`） |
| LCD_RST | D17 | 硬件复位 |
| LED | 3V3 | 若模块无内部上拉则必须接 3V3；勿接 5V |

CTP 触摸引脚与 SD 卡 `SD_CS` 暂不使用。

## 编译与烧录

### Arduino IDE

1. 用 Arduino IDE 打开 `esp32/tft_isotherm_demo/tft_isotherm_demo.ino`。
2. 确认已安装 `esp32` 开发板包和 `LovyanGFX` 库。
3. 开发板选择 `ESP32 Dev Module`，选择对应 COM 口后点击上传。
4. 串口监视器以 `115200` 波特率观察 `[Thermo_Owl] ESP32 TFT ST7796S simulation started (480x320, SPI3_HOST)`。

### 命令行编译验证（不写入仓库产物）

```powershell
& "D:\Arduino\Arduino IDE\resources\app\lib\backend\resources\arduino-cli.exe" `
  --config-file "$env:USERPROFILE\.arduinoIDE\arduino-cli.yaml" `
  compile --fqbn esp32:esp32:esp32 `
  --build-path "$env:TEMP\thermo_esp32_build" `
  --output-dir "$env:TEMP\thermo_esp32_out" `
  esp32/tft_isotherm_demo
```

## 常见问题排查

- **白屏 / 黑屏不亮**：先检查 `LED` 背光是否接 `3V3`；若背光亮但无画面，检查 `CS(D5)`、`RS(D16)`、`RST(D17)`、`SCK(D18)`、`MOSI(D23)` 接线。
- **红蓝反色（高温变蓝）**：将 `panel_config.h` 中的 `OWL_TFT_RGB_ORDER` 改为 `true`。
- **整体反相（黑底变白底）**：将 `panel_config.h` 中的 `OWL_TFT_INVERT` 改为 `true`。
- **画面撕裂 / 噪点 / 花屏**：杜邦线较长时，将 `OWL_TFT_SPI_FREQ_WRITE` 降到 `27000000` 或 `20000000`。
- **提示 `VSPI_HOST` 未声明**：`panel_config.h` 已默认使用 `SPI3_HOST`。

## 主机测试与离线预览

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/tft_isotherm_demo tests/host/tft_isotherms_test.c esp32/tft_isotherm_demo/simulated_field.c esp32/tft_isotherm_demo/tft_isotherms.c -o "$env:TEMP\tft_isotherms_test.exe"
& "$env:TEMP\tft_isotherms_test.exe"
python tests/host/render_tft_preview.py "$env:TEMP\tft-preview.png"
```

[模拟帧预览](../../traces/tft-simulation/preview.png)由相同渲染代码生成。验证状态见[实验记录](../../traces/tft-simulation/README.md)。

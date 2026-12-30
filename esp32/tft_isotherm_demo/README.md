# ESP32 彩屏模拟热场与等温线演示

本目录归档 ESP32 侧的 `ST7796S`（480×320）彩屏显示演示工程，复用与主机测试完全相同的纯 C 渲染模块：

- `simulated_field.{h,c}`：在 31×21 网格上生成随帧号移动的模拟双热源，温度单位为 0.01°C（20.00～32.00°C）。
- `tft_isotherms.{h,c}`：按 `OWL_TFT_TILE_ROWS`（8 行）分块执行双线性插值并绘制 256 色 RGB565 渐变、2°C 白色等温线和右侧色标，输出大端 RGB565 像素。
- `panel_config.h`：封装已验证的 LovyanGFX 总线、引脚、色序、方向与刷新间隔宏。
- `tft_isotherm_demo.ino`：Arduino 入口，使用 `lgfx::swap565_t` 零拷贝接收大端 RGB565 图块并在块间调用 `yield()` 让出调度。

> 边界说明：本工程默认使用合成数据，可在显示任务接入已解码网格，不代表实测表面温度，也不启用任何舵机 PWM 通道或双板 UART 通信。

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
4. 串口监视器以 `115200` 波特率观察 `[Thermo_Owl] ESP32 TFT ST7796S display started (480x320, SPI3_HOST)`。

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
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/tft_isotherm_demo tests/host/tft_isotherms_test.c esp32/tft_isotherm_demo/simulated_field.c esp32/tft_isotherm_demo/tft_isotherms.c esp32/tft_isotherm_demo/field_grid.c -o "$env:TEMP\tft_isotherms_test.exe"
& "$env:TEMP\tft_isotherms_test.exe"
gcc -std=c11 -O2 -Wall -Wextra -Werror -Iesp32/tft_isotherm_demo tests/host/field_grid_test.c esp32/tft_isotherm_demo/field_grid.c esp32/tft_isotherm_demo/tft_isotherms.c -o "$env:TEMP\field_grid_test.exe"
& "$env:TEMP\field_grid_test.exe"
python tests/host/run_tft_loop.py
python tests/host/render_tft_preview.py "$env:TEMP\tft-preview.png"
```

[模拟帧预览](../../traces/tft-simulation/preview.png)由相同渲染代码生成。验证状态见[实验记录](../../traces/tft-simulation/README.md)。

## 等温线

按左上、右上、右下、左下的顺序使用 Marching Squares。相等时归高温侧，平边不做除法。对角歧义取双线性中心值判断连通方向。每条线段先算完整的端点与像素位置，再按当前行块裁剪，防止相邻块断线。色标固定 20～32°C，超出量程的颜色限幅，原始网格保持不变。

## 清宇的网格如何接入

显示任务接收按各轴均匀采样的 31 列 × 21 行表面温度网格。调用方先核对会话、标定、坐标范围、单位和整帧版本。原 [OwlFieldSubmit](field_grid.h) 适合物理宽高比 3∶2 的网格。其他比例使用 OwlFieldSubmitMap，传入实际扫描宽度和纵深（毫米），按原比例居中放进 360×240 像素区域。拒收零尺寸或缩放后不足每格一像素的范围。

```cpp
// X 从 -500 到 500 mm，Y 从 300 到 1300 mm，显示 240×240。
bool ok = OwlFieldSubmitMap(OwlDisplayInbox(), values, 651, mask, 82,
                           version, first_ms, last_ms, done, total,
                           1000, 1000, nullptr);
```

- values 为连续 int16_t，单位 0.01°C。第 0 行对应地面最下方，屏幕上方对应 +Y。mask 为 82 字节，索引 i = y × 31 + x，第 i / 8 字节的第 i % 8 位为 1 表示有效，低位在先。四角有缺失的单元一律画斜线。
- version 在同一会话递增，支持回绕。first_ms、last_ms 为同一次启动内的采样时刻。进度来自已执行点数 done 和计划点数 total，包含失败测点，因此进度 100% 也可能留有缺口。
- 单线程拥有收件箱，跨线程先用队列转交。只保留最新整帧，帧间切换。重连换会话时在同一任务清零收件箱，旧会话数据由通信层隔离。未收到首帧时标明 SIM，接收后不再自动切回模拟值。
- 每轮 loop 最多写 8 行，帧起点间隔至少 200 ms。现有驱动未实现 UART 分片重组、链路超时提示或运动控制。显示任务不能承担 STOP 处理。

## 按键图层与缺测

独立演示仍默认叠加等温线。接入按键时，显示任务先调用 OwlDisplayLayer(0) 对齐首页，再将已解码的 F2 或 HOME 图层传给 OwlDisplayLayer。图层编号 0～4 依次为热场、等温、差分、可信度、风险。当前帧结束后才应用最新请求，外部网格不变时也能重绘。温度图沿用固定 20～32°C 色标，白线每 2°C 一条。

OwlFieldSubmitMap 的最后一个参数可提供同版本的 OwlMapCells，调用前用 OwlMapCellsInit 标记全缺测。每格索引为 y × 30 + x，左下为原点。只有四角温度都有效的格子才能显示附加值。

| 图层 | 上游输入 | 无效标记 |
|---|---|---|
| 差分 | 当前减参考，单位 0.01°C，蓝至红显示 −4 至 +4°C | INT16_MIN |
| 可信度 | 0～100 整数百分比 | 大于 100 |
| 结露风险 | 0 安全、1 关注、2 风险 | 大于 2 |

缺测格显示斜线。差分、可信度和风险各自判断可用性，当前层没有任何已覆盖且数值有效的格子时显示 NO DATA。其他层有值不会取消提示，已覆盖格的合法零值正常显示。此接口只接收上游结果，不估算可信度或风险。数据按值复制，双缓冲新增约 4.8 KB，建议静态分配。结构体仅在显示端使用，不能直接当成 UART 报文。见[主机验证和回放命令](../../traces/tft-simulation/README.md)。

## 可选显示串口联调

[显示数据格式与回放](DISPLAY_UART.md)沿用 #35 的 FIELD 和 UI 试验格式。默认仍运行本地模拟，显式打开串口后仅显示收到的匹配网格与页面状态。

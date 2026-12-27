# OLED 与彩屏模拟演示

OLED 继续运行空气温度模拟曲线，彩屏独立任务显示移动双热源、2°C 等温线和 20～32°C 色标。两者都使用模拟数据。彩屏每次传输 8 行，块间让出 CPU。彩屏初始化或传输失败时会重试，OLED 任务继续运行。

## 硬件与接线

照片中的背板标记和 14 针排列与 LCDWIKI MSP3526 相符。参考手册介绍 ST7796S，规格图中也出现 ST7796U。实际控制器及色序尚需实物验证。以下接法依据该参考模块，接线前核对实物供电规格和丝印。无法确认时先停止供电。

先拔掉 USB，再按丝印连接。OLED 保持原接线。彩屏不插 SD 卡，触摸功能暂不接入。

| 彩屏 | BearPi-HM Nano |
|---|---|
| VCC | VCC5.0 |
| GND | GND |
| LCD_CS | IO05 |
| LCD_RST | IO08 |
| LCD_RS | IO07 |
| SDI(MOSI) | IO09 |
| SCK | IO10 |

参考模块的 LED 控制脚悬空时由板上电阻拉高。其余引脚暂不连接。参考模块标称 5V、背光约 95mA，确认 USB 电源和开发板供电路径有足够余量。信号使用 3.3V。不要将 5V 接到 GPIO。检查 VCC/GND 极性后再接 USB。

参考资料见 [LCDWIKI 用户手册](https://www.lcdwiki.com/res/MSP3525_MSP3526/3.5inch_SPI_Module_MSP3525_MSP3526_User_Manual_EN.pdf)和[规格书](https://www.lcdwiki.com/res/MSP3525_MSP3526/MSP3525_MSP3526_Specification_EN_V1.0.pdf)。

## 构建与下载

使用根 README 中记录的 BearPi SDK 和工具链，在 Linux 环境执行

```sh
bash firmware/app/dual_demo/build-sdk.sh /path/to/bearpi
```

脚本临时启用 SDK 的 SPI 配置并切换 sample feature，退出时恢复两处配置。构建输出为 SDK 下的 `out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin`。烧录完整镜像会覆盖板上程序。

使用 HiBurn 选择该镜像和板子的串口，开始下载后按 RESET。串口以 115200 8N1 观察 OLED 和 TFT 启动日志。确认 OLED 曲线与彩屏热场持续更新，再断开电脑，用 USB 电源验证双屏继续运行。若彩屏黑屏，先断电检查供电、背光、复位和 SPI 接线。色序或方向不正确时检查控制器型号和 `0x36` 配置。

## 主机验证

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/field -Ifirmware/render tests/host/tft_isotherms_test.c firmware/field/simulated_field.c firmware/render/tft_isotherms.c -o /tmp/tft_test
/tmp/tft_test
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/field -Ifirmware/render -Ifirmware/drivers tests/host/st7796s_test.c firmware/drivers/st7796s.c -o /tmp/st7796s_test
/tmp/st7796s_test
python3 tests/host/render_tft_preview.py /tmp/tft-preview.png
```

[模拟帧预览](../../../traces/tft-simulation/preview.png)来自相同的渲染代码。上板状态见[实验记录](../../../traces/tft-simulation/README.md)。

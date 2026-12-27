# OLED 模拟温度曲线演示

演示使用固定的模拟温度序列，每 3 秒加入一个样本。启动时预填最近 300 秒，显示当前温度、时间刻度和曲线。模拟数据包含周期性缺测，缺测处断线。此演示不需要 DHT11，也不代表真实环境温度。

## 四针 I²C 接线

先拔掉 USB，确认模块为 SSD1309 128×64、支持 3.3 V 且工作在 I²C 模式。按模块丝印接线，模块针脚排列以实物为准。

| OLED | BearPi-HM Nano 丝印 |
|---|---|
| GND | GND |
| VCC | VCC3.3 / 3V3 |
| SDA | IO00 / IIC_SDA |
| SCL | IO01 / IIC_SCL |

四针模块需具备自身上电复位电路。默认固件不使用 IO02。检查 I²C 上拉电压为 3.3 V。官网 Pinout 表与 SDK 原理图的连接器编号方式不同，请按实物丝印核对电源和信号，必要时用万用表确认 3.3 V 与地。无法确认时不要接电。若模块标记或接口不同，先核对模块手册。默认七位地址为 `0x3C`，可在 `board/oled_i2c.h` 中改为 `0x3D`。带独立复位脚的模块可设置 `OWL_OLED_EXTERNAL_RESET`，使用 IO02 前需核查板载负载。

## 构建

使用根 README 记录的 BearPi SDK 提交与工具链。在 Linux 中将工具链加入 PATH 后执行

```sh
bash firmware/app/oled_demo/build-sdk.sh /path/to/bearpi
```

脚本将演示源码复制到 SDK 的 `sample/thermo_oled_demo`，临时切换 sample 的 feature，退出时恢复原 `sample/BUILD.gn`。输出为 SDK 下的 `out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin`。构建会更新 SDK 的输出目录，烧录完整镜像会覆盖板上原程序。

使用 HiBurn 选择对应 COM 口和完整镜像，开始下载后按 RESET。下载完成后重新启动，串口以 115200 8N1 观察 `OLED simulation v1`。断开电脑并用独立 USB 电源供电，观察曲线继续变化。

## 主机验证

```sh
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/history -Ifirmware/render tests/host/oled_curve_test.c firmware/history/temperature_history.c firmware/render/oled_curve.c -o /tmp/oled_curve_test
/tmp/oled_curve_test
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/drivers tests/host/ssd1309_test.c firmware/drivers/ssd1309.c -o /tmp/ssd1309_test
/tmp/ssd1309_test
python3 tests/host/render_oled_preview.py /tmp/oled-preview.png
```

[模拟帧预览](../../../traces/oled-simulation/preview.png)由同一绘制代码生成，颜色仅用于预览。主机测试覆盖缺测、零度、负温、时间回绕、环形覆盖和总线失败后的页重传。[上板记录](../../../traces/oled-simulation/README.md)确认模拟曲线显示、持续刷新及独立供电。多级长期历史摘要和 DHT11 接入仍待完成。

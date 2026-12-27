# firmware/render

将只读快照绘制为 OLED 页。热场网格经通信发布，由 [ESP32](../../esp32/README.md) 在本地绘制 TFT 图块与等温线。

`oled_curve.c` 生成 SSD1309 的 128×64 页缓冲，绘制模拟标记、温度、时间刻度和曲线。无效或不连续样本之间断线，纵轴范围随可见数据扩展。见 [OLED 演示](../app/oled_demo/README.md)。
# 显示渲染

OLED 曲线见 `oled_curve`。彩屏使用 `tft_isotherms` 将模拟网格绘制为 480×320 RGB565 图像，包含每 2°C 的白色等温线和温度色标。调用方按行分块提供缓冲区，像素高字节在前。

[模拟预览](../../traces/tft-simulation/preview.png)由固件相同的渲染代码生成。主机检查见 [彩屏测试](../../tests/host/tft_isotherms_test.c)。

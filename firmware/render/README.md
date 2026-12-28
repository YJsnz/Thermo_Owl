# firmware/render

将只读快照绘制为 OLED 页。热场网格经通信发布，由 [ESP32](../../esp32/README.md) 在本地绘制 TFT 图块与等温线。

`oled_curve.c` 生成 SSD1309 的 128×64 页缓冲，绘制模拟标记、温度、时间刻度和曲线。无效或不连续样本之间断线，纵轴范围随可见数据扩展。见 [OLED 演示](../app/oled_demo/README.md)。

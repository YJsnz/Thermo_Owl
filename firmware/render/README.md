# firmware/render

将只读快照绘制为 OLED 页或 TFT 图块，由各显示线程提交给驱动。

`oled_curve.c` 生成 SSD1309 的 128×64 页缓冲，绘制模拟标记、温度、时间刻度和曲线。无效或不连续样本之间断线，纵轴范围随可见数据扩展。见 [OLED 演示](../app/oled_demo/README.md)。

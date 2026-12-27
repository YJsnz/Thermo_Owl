# firmware/drivers

按器件拆分 SSD1309、DHT11、BH1750、ST7735S、SG90、GD60914F。仅通过 board 操作硬件。

`ssd1309.c` 通过注入的 I²C 写入接口初始化屏幕，并比较前后帧，仅刷新变化页。写入失败时该页在下一次刷新中重传。实际接线与刷新验证见 [OLED 演示](../app/oled_demo/README.md)。

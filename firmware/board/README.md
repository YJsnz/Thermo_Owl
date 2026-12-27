# firmware/board

隔离 BearPi 引脚、单调时钟、总线事务、UART 和 LiteOS-M 适配。TFT SPI 与舵机 PWM 由 [ESP32](../../esp32/README.md) 管理。

当前 `buttons.c` 使用 BearPi GPIO 11、12 读取 F1、F2，`button_debounce.c` 以连续三次采样确认状态变化。调用方负责按固定间隔采样。此接口用于板级输入自检，显示模式和长短按逻辑由应用输入任务管理。

`tft_spi.c` 使用 SPI0 的 IO09、IO10 和 GPIO IO05、IO07、IO08。接线与电源要求见[双屏演示](../app/dual_demo/README.md)。

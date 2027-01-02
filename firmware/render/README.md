# firmware/render

将只读快照绘制为 OLED 页。热场网格经通信发布，由 [ESP32](../../esp32/README.md) 在本地绘制 TFT 图块与等温线。

`oled_curve.c` 生成 SSD1309 的 128×64 页缓冲，绘制模拟标记、温度、时间刻度和曲线。无效或不连续样本之间断线，纵轴范围随可见数据扩展。见 [OLED 演示](../app/oled_demo/README.md)。

`oled_pages.c` 提供正式四页 OLED 渲染（纯整数零堆分配，输入范围校验与宽缓冲防截断）：
1. `OWL_TEMP_PAGE`：空气温度历史实线（`-50.0..125.0 °C`，缺测/越界断线且保留孤立恢复点、CUSUM 标记）+ `x=102` `now` 分割线 + 右侧卡尔曼预测虚线与 ±1σ 线性插值示意漏斗（`kalman` 无效、越界或 `sigma < 0` 时严格留空）。
2. `OWL_RH_PAGE`：相对湿度曲线（`0..100%`）与整数露点近似参考（仅 `temp` 合法且 `1 <= RH <= 100` 时显示）。
3. `OWL_LUX_PAGE`：光照强度自适应曲线（`0..100000 lux`）。
4. `OWL_DIAG_PAGE`：ADS 调度策略、`LC/HI` 模式、忙占比、完成/违约计数、`DHT` 统计、`Wi-Fi/UART` 与扫描状态。

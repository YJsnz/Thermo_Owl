# firmware/field

根据有效点分块重建热场，计算等温线和结露风险，并规划视场约束下的粗扫与复测调度。保留未覆盖区域。

## 集中配置
默认参数统一定义在根目录 [config/thermo_owl_config.h](../../config/thermo_owl_config.h)（`OWL_CFG_FIELD_*` 与 `OWL_CFG_SCAN_*`）。

## 已实现模块
- `thermal_field.{h,c}`：质量加权正则化 IDW 插值，输出与 ESP32 `field_grid.h` 字节级兼容的 `31×21` 网格与 `82` 字节 LSB 位掩码；支持合法 `0°C` 与负温，精确命中保留实测值，邻居不足/权重和过小留未知；内置 Magnus 闭式露点（`17.62 / 243.12`）与结露三级风险评估。
- `scan_planner.{h,c}`：视场圆锥投影足迹计算与掠射角拒绝、6×6 蛇形粗扫路径、二阶段复测优先级评分（`S=0.35G+0.30D+0.20U+0.15A`，无历史自动重归一）、剩余时间预算贪心选择（平局按 `point_id` 稳定打破）及四分加密停止判定。

## 主机验证

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/field -Iesp32/tft_isotherm_demo tests/host/thermal_field_test.c firmware/field/thermal_field.c esp32/tft_isotherm_demo/field_grid.c -lm -o "$env:TEMP\thermal_field_test.exe"
& "$env:TEMP\thermal_field_test.exe"
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/field tests/host/scan_planner_test.c firmware/field/scan_planner.c -lm -o "$env:TEMP\scan_planner_test.exe"
& "$env:TEMP\scan_planner_test.exe"
```

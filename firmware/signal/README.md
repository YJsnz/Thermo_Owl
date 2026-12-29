# firmware/signal

校验环境样本，识别事件，估计温度并在真值到达前登记预测。

## 集中配置
默认参数统一定义在根目录 [config/thermo_owl_config.h](../../config/thermo_owl_config.h)，支持在编译时通过 `-DOWL_CFG_...` 覆盖做对比实验。

## 调用前提
- 调用方须先经样本校验/质量位过滤（如 PR #13）后再输入有效温度，区分缺测与合法 `0°C`。
- 时标必须严格单调递增（拒绝重复或倒序样本）；预测真值必须严格晚于 `issued_ms`。
- `OWL_CFG_KF_REQUIRE_CUSUM_FOR_BOOST` 默认 `0`（独立模式，任一条件触发 `q` 放大）；接入 CUSUM 联动后可设为 `1`（严格 `AND`）。
- 板端使用 `OwlForecastEval`（默认容量 `128`，约 `8.4 KB`）时应采用静态或堆外固定分配，避免占用线程栈。

## 已实现模块
- `kalman_temp.{h,c}`：按[技术设计说明书](../../docs/Thermo_Owl_技术设计说明书.md)第 06 节实现的二维温度卡尔曼滤波器（状态 `x=[T,v]^T`，Joseph 对称协方差更新，单次大创新放大 `R`，连续同向/CUSUM 提示提升 `q`，连续 3 次缺测断线重初始化，合法 0°C 与负温保留，32 位时钟回绕安全）。
- `forecast_eval.{h,c}`：30s / 60s 预测预登记与评估器，对照保持法（HOLD）、过去 60s 线性拟合（LINREG，零时间方差退回保持法）与二维卡尔曼（KALMAN），按 `±半采样周期` 匹配真值并统计 `MAE`、`RMSE` 与覆盖率，仅依据已到期误差滚动选择最优模型。

## 主机验证

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/signal tests/host/kalman_temp_test.c firmware/signal/kalman_temp.c -lm -o "$env:TEMP\kalman_temp_test.exe"
& "$env:TEMP\kalman_temp_test.exe"
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/signal tests/host/forecast_eval_test.c firmware/signal/forecast_eval.c firmware/signal/kalman_temp.c -lm -o "$env:TEMP\forecast_eval_test.exe"
& "$env:TEMP\forecast_eval_test.exe"
```

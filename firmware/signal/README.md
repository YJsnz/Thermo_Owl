# firmware/signal

校验环境样本，识别事件，估计温度并在真值到达前登记预测。

## 集中配置
默认参数统一定义在根目录 [config/thermo_owl_config.h](../../config/thermo_owl_config.h)，支持在编译时通过 `-DOWL_CFG_...` 覆盖做对比实验。

## 调用前提
- 调用方须先经样本校验/质量位过滤（见 [Sample/CUSUM 质量校验](../core/README.md)）后再输入有效温度，区分缺测与合法 `0°C`。
- 时标必须严格单调递增（拒绝重复或倒序样本）；预测真值必须严格晚于 `issued_ms`。
- `OWL_CFG_KF_REQUIRE_CUSUM_FOR_BOOST` 默认 `0`（独立模式，任一条件触发 `q` 放大）；接入 CUSUM 联动后可设为 `1`（严格 `AND`）。
- 板端使用 `OwlForecastEval`（默认容量 `128`，约 `8.4 KB`）时应采用静态或堆外固定分配，避免占用线程栈。

## 已实现模块
- `kalman_temp.{h,c}`：按[技术设计说明书](../../docs/Thermo_Owl_技术设计说明书.md)第 06 节实现的二维温度卡尔曼滤波器（状态 `x=[T,v]^T`，Joseph 对称协方差更新，单次大创新放大 `R`，连续同向/CUSUM 提示提升 `q`，连续 3 次缺测断线重初始化，合法 0°C 与负温保留，32 位时钟回绕安全）。
- `forecast_eval.{h,c}`：30s / 60s 预测预登记与评估器，对照保持法（HOLD）、过去 60s 线性拟合（LINREG，零时间方差退回保持法）与二维卡尔曼（KALMAN），按 `±半采样周期` 匹配真值并统计 `MAE`、`RMSE` 与覆盖率，仅依据已到期误差滚动选择最优模型。

## CUSUM 与 AlgorithmTask 交接

每通道、每次启动单独初始化一个 OwlCusum。稳定期前 N 个有效样本用 Welford 算法估计均值与样本标准差，噪声下限取传感器量化粒度。检测期基线固定，双侧标准化累积量严格超过 h 时报告一次事件。冷却结束或有效样本间隔过长后重新预热。预热阶段须由调用方选择稳定环境。

```c
OwlCusum air;
OwlCusumConfig cfg = {
    .policy = {OWL_AIR_TEMP, -4000, 8000, 6000},
    .warmup = 8, .cooldown_ms = 9000, .max_gap_ms = 9000,
    .sigma_min = 10, .k = 0.5, .h = 5
};
if (!OwlCusumInit(&air, &cfg, boot_id)) return;
/* 以下每个样本调用一次，air 在循环外保存 */
OwlSignalResult r = OwlSignalStep(&air, raw, now_ms);
```

- 保留 r.sample 的时间、原始值、单位与质量位。仅 r.accepted 为真时把新测量送给清宇。温度除以 100.0 转成 °C。预热和冷却期间继续送有效值。重复、倒序、跨启动、无效和过期样本不更新检测器。
- r.change 为 OWL_RISE 或 OWL_FALL 时记录样本、mean、sigma、score 和配置。事件只供上层评估，照度变化不能直接启动扫描。滤波、预测及运动授权由各自模块处理。
- 示例的量程、噪声下限、年龄、间隔和冷却均为模拟值。接入真实设备后按通道重新确定，尤其不能用存储单位推断传感器精度。

### CUSUM 数值边界与恢复

原始值为整数，`sigma_min` 必须有限且至少为 1 个原始计数。温度的 1 个计数代表 0.01°C，湿度为 1%RH，照度为 1 lx。调用方还需按设备实际量化步长提高下限。例如每次跳变 0.1°C 的温度源应至少设为 10。禁止用极小浮点数代替传感器分辨率。

非法配置使初始化返回 false 并清空实例，后续调用标记 INVALID 和 BAD_POLICY，须重新初始化。若运行中检测到损坏的统计状态或非有限累积量，当前样本保留原值并标记 INVALID 和 NUMERIC_ERROR，accepted 为假，无变化事件，输出统计量为零。检测器清除基线、累积量和冷却状态，保留已接收样本的时间与序号，下一份有效新样本开始重新预热。编译时须保留浮点非有限值检查，不启用 `-ffast-math`。

### CUSUM 主机复现

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/core -Ifirmware/signal tests/host/cusum_test.c firmware/signal/validate.c firmware/signal/cusum.c -lm -o cusum_test
./cusum_test
```

合成序列按 3 秒采样，25°C 上下交替 0.05°C 共 1200 点，期间 0 次告警。随后跳过校验失败和过期点。+0.10°C 阶跃在第 11 点越阈（自首个变化点起 30 秒），冷却后用 25.20°C 建立新基线，−0.30°C 在第 3 点越阈（6 秒）。结果仅说明固定输入下的行为，实测误报率与阈值待标定。

## 卡尔曼与预测评估主机验证

[空气温度交接入口](air_handoff.h)由 AlgorithmTask 单写。每次启动初始化 OwlAirHandoff 和滤波器，采样策略的量程须在滤波器支持范围内。对每条原始空气样本调用一次 OwlAirStep，不要再对同一检测器重复调用 OwlSignalStep。保留返回值中的 signal.sample 和 signal.change 供记录。滤波器由调用方持有，按以下方式消费，返回值异常须交给上层处理。

```c
OwlAirResult r = OwlAirStep(&air, raw, now_ms);
if (r.action == OWL_AIR_MEASURE)
    return OwlKalmanTempUpdate(&kf, r.signal.sample.t_mono_ms, r.temp_c,
                               r.signal.change != OWL_NO_CHANGE, &step);
if (r.action == OWL_AIR_MISSING)
    return OwlKalmanTempStepMissing(&kf, r.signal.sample.t_mono_ms);
return 0;  /* SKIP，不产生新的估计 */
```

仅新鲜且顺序正确的采样槽可以触发一次测量或缺测。收到故障记录时推进序号和时标，故障值不转成 0°C。跨启动、错通道、未来、过期、倒序或重复记录仅保留诊断。SUSPECT 原样交接，滤波器自行判别创新异常。本入口不改滤波参数或预测评估策略。

若整条消息未到，AlgorithmTask 按采样计划判断超时，按槽顺序串行处理超时与到达事件。每个槽的 slot_ms 必须与该槽记录的 t_mono_ms 一致，使用同一启动的单调时钟，比较间隔小于 2³¹ ms。不要用队列到达时间代替采样时间。若实际采集有抖动，调用方须先统一槽标识。重启后重新初始化交接对象与滤波器。

```c
if (OwlAirSettleMissing(&air, boot_id, slot_ms, now_ms))
    return OwlKalmanTempStepMissing(&kf, slot_ms);
return 0;  /* 已结算、跨启动或时间无效 */
```

超时只推进时标，不猜测全局序号，也不构造原始值。不能绕过交接入口直接给滤波器计缺测。例：4000 ms 槽在 4500 ms 结算后，即使 5000 ms 才到的读数仍在有效期内，也只返回 SKIP，不能再次更新滤波器或 CUSUM。

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/core -Ifirmware/signal tests/host/air_handoff_test.c firmware/signal/air_handoff.c firmware/signal/validate.c firmware/signal/cusum.c firmware/signal/kalman_temp.c -lm -o air_handoff_test
./air_handoff_test
```

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/signal tests/host/kalman_temp_test.c firmware/signal/kalman_temp.c -lm -o "$env:TEMP\kalman_temp_test.exe"
& "$env:TEMP\kalman_temp_test.exe"
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/signal tests/host/forecast_eval_test.c firmware/signal/forecast_eval.c firmware/signal/kalman_temp.c -lm -o "$env:TEMP\forecast_eval_test.exe"
& "$env:TEMP\forecast_eval_test.exe"
```

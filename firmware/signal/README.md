# firmware/signal

## AlgorithmTask 交接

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

## 主机复现

```sh
gcc -std=c11 -Wall -Wextra -Werror -Ifirmware/core -Ifirmware/signal tests/host/cusum_test.c firmware/signal/validate.c firmware/signal/cusum.c -lm -o cusum_test
./cusum_test
```

合成序列按 3 秒采样，25°C 上下交替 0.05°C 共 1200 点，期间 0 次告警。随后跳过校验失败和过期点。+0.10°C 阶跃在第 11 点越阈（自首个变化点起 30 秒），冷却后用 25.20°C 建立新基线，−0.30°C 在第 3 点越阈（6 秒）。结果仅说明固定输入下的行为，实测误报率与阈值待标定。

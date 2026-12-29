# firmware/core

定义 Sample、Point、Frame、质量位和单位。只依赖标准 C，不引入 SDK。

已实现 [OwlSample](sample.h) 和[质量位](quality.h)。SensorTask 原样填写 boot_id、seq、启动内单调毫秒、通道、原始值、单位和驱动错误。温度使用 0.01°C，湿度使用整数 %RH，照度使用整数 lx。空气温度和表面温度分开。Point、Frame 待对应模块定义。

AlgorithmTask 按通道配置 OwlSamplePolicy，调用 [OwlValidate](../signal/validate.h) 获取标记副本。上下限与最大年龄均含端点。过期置 STALE，跨启动同时置 INVALID，半周期外或未来时间拒收。驱动超时、校验失败、通信失败、遮挡和饱和分别保留原因。不要把缺测改成 0。

清宇的滤波入口只对校验后且 OwlSampleUsable(&s) 的新测量更新。SUSPECT 保留给滤波模块调整权重。队列积压时以消费时刻复核新鲜度。板端时钟差值须小于 2³¹ ms。

## 板端质量位与 env v1 交接

下述映射依据 [PR #12](https://github.com/YJsnz/Thermo_Owl/pull/12) 的本地契约快照 `28d6c87`，供肖振豪联调确认。本模块只提供质量位转换，启动标识、时间扩展、消息序列化和发送由相应模块实现。

板端 `flags` 使用 32 位。bit 0 为 INVALID，bit 1 为 STALE，bit 2～12 为错误原因，bit 13 为 SUSPECT，bit 14 为 NUMERIC_ERROR。bit 15～31 保留。发现未知位时保留全部原始位并追加 INVALID，拒绝送入滤波与 CUSUM。新增可用位须先更新质量定义、映射和回归测试。

传输时对校验后的副本调用 `OwlEnvV1Flags(sample.flags)`。原始值与详细原因留在板端，禁止用低两位截断代替转换，也不向严格校验的 env 消息添加字段。

| 板端状态 | env.flags | 示例 |
|---|---:|---|
| 正常或仅 SUSPECT | 0 | 合法 0°C 保留 0。SUSPECT 在 v1 无独立编码 |
| INVALID、任一错误原因或未知位 | 1 | 校验失败 9、数值故障 16385、bit 31 单独置位 |
| 仅过期，允许同时含 SUSPECT | 2 | STALE |
| 无效且过期 | 3 | 跨启动样本在板端标记为两者，禁止冒用当前启动号发送 |

### 交给消息层的字段约定（待双方确认）

- `boot_id` 由启动模块每次生成新的 uint32 标识，保证同一设备的启动标识不复用。建议编码为固定 8 位小写十六进制字符串，不加 0x，例如 42 编为 `"0000002a"`。重传保留原标识。不能保证唯一时须修订生成策略，不能用截断字符串充当启动号。
- `t_mono_ms` 由同一时钟维护者在采样时扩展成 uint64，首次从本次启动的时钟原点开始累计。相邻读数差必须小于 2³¹ ms，使用 `delta = (uint32_t)(now32 - prev32)`，再执行 `time64 += delta`。例如 0xfffffffb → 5 的增量为 10 ms，首次回绕后为 4294967301 ms。扩展后的采样时标随记录保存，禁止按乱序到达时间推算回绕。重启清零，断档无法判定时报告时间异常。
- `seq` 使用本次启动内从 0 递增的全局消息序号，重传复用原号，不使用各通道独立计数器拼接。若板端 seq 仅在单通道唯一，则由消息层分配并保留对应关系。耗尽 uint32 前须切换到新的合法启动标识，不能在同一启动内重复使用。
- 空气温度、湿度、照度依次映射为 `air_temperature/centi_celsius`、`humidity/percent_rh`、`illuminance/lux`，保留整数 value。表面温度不进入 env。即使标记 INVALID，v1 仍拒绝超出 0～100 的湿度、负照度和错误单位。此类样本保留在本地诊断中，待契约方定义诊断通道，不补零或强制限幅。

## 主机复现

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/core -Ifirmware/signal tests/host/sample_test.c firmware/signal/validate.c -o sample_test
./sample_test
```

测试穷举 32,768 种已定义位组合，逐位检查 17 个保留位及过期叠加情况。仅验证 C 端质量转换，不代表已完成网络联调。

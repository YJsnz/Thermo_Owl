# firmware/core

定义 Sample、Point、Frame、质量位和单位。只依赖标准 C，不引入 SDK。

已实现 [OwlSample](sample.h) 和[质量位](quality.h)。SensorTask 原样填写 boot_id、seq、启动内单调毫秒、通道、原始值、单位和驱动错误。温度使用 0.01°C，湿度使用整数 %RH，照度使用整数 lx。空气温度和表面温度分开。Point、Frame 待对应模块定义。

AlgorithmTask 按通道配置 OwlSamplePolicy，调用 [OwlValidate](../signal/validate.h) 获取标记副本。上下限与最大年龄均含端点。过期置 STALE，跨启动同时置 INVALID，半周期外或未来时间拒收。驱动超时、校验失败、通信失败、遮挡和饱和分别保留原因。板端始终保留原始读数和详细原因，网络占位值不得写回 `OwlSample`。

清宇的滤波入口只对校验后且 OwlSampleUsable(&s) 的新测量更新。SUSPECT 保留给滤波模块调整权重。队列积压时以消费时刻复核新鲜度。板端时钟差值须小于 2³¹ ms。

## 板端质量位与 env v1 交接

下述映射依据 [PR #12](https://github.com/YJsnz/Thermo_Owl/pull/12) 的 [81e2799](https://github.com/YJsnz/Thermo_Owl/commit/81e2799dac67a01f40f345ec16e87f71411e2319)。本模块只实现板端质量位到 env 初始标志的转换。下文的历史值选择、时间扩展、序列化与发送规则供消息层联调使用，尚未接入。

板端 `flags` 使用 32 位。bit 0 为 INVALID，bit 1 为 STALE，bit 2～12 为错误原因，bit 13 为 SUSPECT，bit 14 为 NUMERIC_ERROR。bit 15～31 保留。发现未知位时保留全部原始位并追加 INVALID，拒绝送入滤波与 CUSUM。新增可用位须先更新质量定义、映射和回归测试。

### 序列化时如何选择 flags 和 value

对校验后的样本调用 `OwlEnvV1Flags(sample.flags)`，不得直接截取低两位。消息层只在序列化副本上按下表确定最终字段，不向 env 添加板端诊断字段。

| 板端状态 | 初始 flags | 网络副本的处理 |
|---|---:|---|
| 正常或仅 SUSPECT | 0 | 单位和范围符合契约时发送有效整数值，包括真实的 0°C。SUSPECT 在 v1 无独立编码 |
| INVALID、任一错误原因或未知位，且未过期 | 1 | 保留缺测事件，强制 `value=0` 占位 |
| 仅过期，可同时含 SUSPECT | 2 | 使用同一设备、同一次启动、同一通道和单位最近一次有效且在契约范围内的值。无此历史时改发 `flags=3, value=0` |
| 无效且过期 | 3 | 保留缺测事件，强制 `value=0` 占位，即使有历史值也不回填 |

例如，空气温度原始值为 2500 且驱动报告 CHECKSUM，板端校验副本保留 2500 和 `INVALID | CHECKSUM`（9）。网络副本必须发送 `flags=1, value=0`，发送 2500 将被 schema 拒绝。接收端须记录缺测或异常事件，不能把占位 0 画成真实 0°C。只有新的有效读数才能更新有效历史、滤波器和 CUSUM 基线。

### 通道与范围

| kind | unit | 有效整数范围（含端点） |
|---|---|---:|
| air_temperature | centi_celsius | −4000～12500 |
| humidity | percent_rh | 0～100 |
| illuminance | lux | 0～65535 |

表面温度不进入 env。板端采样策略可以更严格。已知通道的读数越界或单位错误时，保留本地诊断，网络副本使用该通道约定的单位并按 INVALID 处理，保留已有的 STALE 位，不把异常值限幅成有效值。

### 启动、时间与去重

- `device` 和 `boot_id` 为 1～64 位 ASCII 字符串，首字符为字母或数字，其余字符只允许字母、数字、下划线、连字符和点号。`device` 与 MQTT 主题一致。每次启动生成新的 `boot_id`，启动期间保持不变。若板端 uint32 标识能保证不复用，可编码为 8 位小写十六进制字符串，例如 42 编为 `"0000002a"`。
- `t_mono_ms` 为启动以来单调不减的整数毫秒，范围为 0～9007199254740991（2^53−1）。由时钟维护者从启动起扩展 32 位计数器，相邻读数间隔须小于 2³¹ ms。按 `delta = (uint32_t)(now32 - prev32)` 更新 `time64 += delta`。例如 0xfffffffb → 5 增加 10 ms，首次回绕后为 4294967301 ms。保存采样时标，不按到达顺序推算回绕。断档无法判断或超出上限时报告异常，不发送非法时标，不在同一次启动内回绕或清零。
- 同一 `(device, boot_id)` 下所有 env 通道共用从 0 开始按产生顺序递增的 `seq`。若板端序号仅在单通道唯一，由消息层另行分配并保存对应关系。用完 4294967295 后停止发送 env 并记录错误，重启生成新 `boot_id` 后才能恢复。禁止同一次启动内换号、回绕或复用序号。
- 同一事件重传须保留原始消息，包括 `boot_id`、`seq` 和 `t_mono_ms`。接收端按 `(device, boot_id, seq)` 去重。不得把重复或乱序的旧样本重新编号当作新的过期事件。重启后清空有效历史，禁止将旧启动的样本改挂当前启动号发送。

## 主机复现

```sh
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/core -Ifirmware/signal tests/host/sample_test.c firmware/signal/validate.c -o sample_test
./sample_test
```

测试穷举 32,768 种已定义位组合，逐位检查 17 个保留位及过期叠加情况。仅验证 C 端质量转换，不代表已完成网络联调。

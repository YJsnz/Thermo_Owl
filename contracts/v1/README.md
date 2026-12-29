# 第一版数据契约

定义 MQTT 公共信封、五类消息和标定包的字段、单位与兼容规则。

配套正常与异常样例，由板端和服务端共同验证。

当前已定义 env 环境消息；point、os、cmd、ack 与标定包待补。

## 公共约定

- 主题：`ts/v1/{device}/{type}`，其中 `{type}` 为 `env`、`point`、`os`、`cmd` 或 `ack`。
- 主题中的 `{device}` 必须与消息体 `device` 完全相同。JSON Schema 只校验消息体，不能表达这个跨字段/传输层约束；该检查由发布端和订阅端实现，并列入[跨端联调](../../tests/integration/README.md)的接入测试。
- 报文为 UTF-8 JSON 对象。公共字段为 `schema`、`device`、`boot_id`、`seq`、`t_mono_ms`、`kind`；各消息类型在自己的 schema 中定义 `kind` 的取值和其余字段。
- `schema` 标识契约和版本，env 固定为 `ts/v1/env`。
- `device` 和 `boot_id` 都是 1～64 个字符的 ASCII 字符串：首字符为字母或数字，其余字符只能是字母、数字、下划线、连字符或点号；不能含空白、控制字符、`/`、`+` 或 `#`。`device` 还必须与 MQTT 主题中的 `{device}` 完全相同。
- `boot_id` 在每次启动时重新生成，同一次启动内保持不变。
- `seq`：env 的作用域是同一 `(device, boot_id)`。在同一次启动内从 0 开始按产生顺序递增，不按 kind 分段，不允许重复。达到 `4294967295` 后不得回绕或复用；板端应停止继续发送 env 消息并记录错误，重启产生新 `boot_id` 后才能继续。
- `t_mono_ms`：启动后的单调毫秒数，同一次启动内单调不减；硬件 32 位计数器必须由板端扩展为 64 位后再填入，不能在报文中回绕或清零。跨重启不能直接比较。服务端需要时另记接收时间和可选时钟偏移，不由板端填入。
- 重传必须保留原 `seq` 与 `t_mono_ms`。env 样本的服务端幂等键为 `(device, boot_id, seq)`；重复投递只入库一次。
- 所有整数都必须在 Web JSON 安全整数范围 ±(2^53-1) 内，以便 JavaScript 精确表示并写入 SQLite INTEGER；`t_mono_ms` 上限为 `9007199254740991`。
- 未知字段按校验失败处理。修改字段、单位或取值须同时更新 schema、样例和校验测试；破坏性变更使用新版本。
- 当前 schema 使用 JSON Schema draft 2020-12。

## env 环境消息

主题：`ts/v1/{device}/env`

一条 env 消息只携带一个环境样本，`kind` 指定该样本的种类：

| kind | unit | value 范围 | value 含义 |
|---|---|---|---|
| `air_temperature` | `centi_celsius` | -4000～12500 | 空气温度，0.01°C（-40.00～125.00°C） |
| `humidity` | `percent_rh` | 0～100 | 相对湿度，整数 %RH |
| `illuminance` | `lux` | 0～65535 | 照度，整数 lx |

这些范围是契约的可存储边界，不是传感器精度或量程承诺。超出范围的读数必须按下面的 INVALID 占位约定发送，不得发出 schema 不允许的 `value`。

### flags 与缺测

`flags` 是质量位：

| flags | 含义 |
|---|---|
| `0` | 有效；`value` 在对应 kind 的范围内 |
| `1` | INVALID；没有有效测量，`value` 必须为 0 仅作占位 |
| `2` | STALE；`value` 为最近一次有效值，仍须在范围内 |
| `3` | INVALID + STALE；按 INVALID 处理，`value` 必须为 0 |

`value` 为 0 且 `flags` 为 0（例如空气温度 0°C）是合法读数。接收端必须为 flags 含 INVALID 的消息记录缺测/异常事件，不能把占位 0 当成真实温度绘制。schema 在 flags 为 1 或 3 时强制 `value` 为 0。

定义：[env.schema.json](env.schema.json)

样例：

- [空气温度 24.12°C](examples/env_air_temperature.json)
- [合法 0°C](examples/env_zero_celsius.json)
- [负温度 -5.00°C](examples/env_negative_temperature.json)
- [湿度 54%RH](examples/env_humidity.json)
- [照度 320 lx](examples/env_illuminance.json)
- [无效读数（空气温度）](examples/env_invalid.json)
- [无效湿度](examples/env_invalid_humidity.json)
- [无效照度](examples/env_invalid_illuminance.json)
- [过期读数 STALE](examples/env_stale.json)

测试命令（在仓库根目录执行）：

```powershell
python -m pip install -r tests/host/requirements.txt
python -B tests/host/contracts_v1_test.py
```

[开发清单](../../TODO.md)

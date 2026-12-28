# 第一版数据契约

定义 MQTT 公共信封、五类消息和标定包的字段、单位与兼容规则。

配套正常与异常样例，由板端和服务端共同验证。

当前已定义 env 环境消息；point、os、cmd、ack 与标定包待补。

## 公共约定

- 主题：`ts/v1/{device}/{type}`，其中 `{device}` 与消息体 `device` 一致，`{type}` 为 `env`、`point`、`os`、`cmd` 或 `ack`。
- 报文为 UTF-8 JSON 对象。公共字段为 `schema`、`device`、`boot_id`、`seq`、`t_mono_ms`、`kind`；各消息类型在自己的 schema 中定义 `kind` 的取值和其余字段。
- `schema` 标识契约和版本，env 固定为 `ts/v1/env`。
- `boot_id` 在每次启动时重新生成，同一次启动内保持不变。
- `seq` 在同一次启动内从 0 开始按产生顺序递增，不允许重复；重传保留原序号，用于服务端去重。
- `t_mono_ms` 为启动后的单调毫秒数，不能跨重启直接比较。服务端需要时另记接收时间和可选时钟偏移，不由板端填入。
- 未知字段按校验失败处理。修改字段、单位或取值须同时更新 schema、样例和校验测试；破坏性变更使用新版本。
- 当前 schema 使用 JSON Schema draft 2020-12。

## env 环境消息

主题：`ts/v1/{device}/env`

一条 env 消息只携带一个环境样本，`kind` 指定该样本的种类：

| kind | unit | value 含义 |
|---|---|---|
| `air_temperature` | `centi_celsius` | 空气温度，整数，单位为 0.01°C |
| `humidity` | `percent_rh` | 相对湿度，整数 %RH，范围 0～100 |
| `illuminance` | `lux` | 照度，非负整数 lx |

`value` 为 0 且 `flags` 为 0 时表示合法的 0°C，不能把 0 当作缺测。无效或过期读数仍上报原始 `value`，由 `flags` 标明：bit0（1）为 INVALID，bit1（2）为 STALE；v1 env 的 `flags` 只允许 0～3。

定义：[env.schema.json](env.schema.json)

样例：

- [空气温度 24.12°C](examples/env_air_temperature.json)
- [合法 0°C](examples/env_zero_celsius.json)
- [无效读数](examples/env_invalid.json)
- [湿度](examples/env_humidity.json)
- [照度](examples/env_illuminance.json)

测试命令（在仓库根目录执行）：

```powershell
python -m pip install -r tests/host/requirements.txt
python -B tests/host/contracts_v1_test.py
```

[开发清单](../../TODO.md)

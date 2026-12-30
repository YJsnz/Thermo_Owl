# 第一版数据契约

定义 MQTT 公共信封、五类消息和标定包的字段、单位与兼容规则。

配套正常与异常样例，由板端和服务端共同验证。

当前已定义 env、point、os、cmd、ack 五类 MQTT 消息和标定包；它们的 schema、样例和契约测试均在 `contracts/v1/` 与 `tests/host/`。

## 公共约定

- 主题：`ts/v1/{device}/{type}`，其中 `{type}` 为 `env`、`point`、`os`、`cmd` 或 `ack`。
- 主题中的 `{device}` 必须与消息体 `device` 完全相同。JSON Schema 只校验消息体，不能表达这个跨字段/传输层约束；该检查由发布端和订阅端实现，并列入[跨端联调](../../tests/integration/README.md)的接入测试。
- 报文为 UTF-8 JSON 对象。设备上行消息 env、point、os、ack 使用公共信封 `schema`、`device`、`boot_id`、`seq`、`t_mono_ms`、`kind`；服务端下行消息 cmd 使用命令信封 `schema`、`device`、`boot_id`、`seq`、`kind`，**不携带 `t_mono_ms`**。各消息类型在自己的 schema 中定义 `kind` 的取值和其余字段。
- 命令没有设备启动后时标。`cmd` 的有效期由 `ttl_ms` 和设备会话校验控制，扫描时长上限由 `limit_ms` 表达；服务端在本地记录命令签发时间。
- `schema` 标识契约和版本：env、point、os、cmd、ack 分别为 `ts/v1/env`、`ts/v1/point`、`ts/v1/os`、`ts/v1/cmd`、`ts/v1/ack`。
- `device` 和 `boot_id` 都是 1～64 个字符的 ASCII 字符串：首字符为字母或数字，其余字符只能是字母、数字、下划线、连字符或点号；不能含空白、控制字符、`/`、`+` 或 `#`。`device` 还必须与 MQTT 主题中的 `{device}` 完全相同。
- `cmd_id`、`roi_id` 作为命令标识符使用与 `device` 相同的字符集和 1～64 字符长度；`ack.cmd_id` 与命令保持一致。
- `boot_id` 在每次启动时重新生成，同一次启动内保持不变。
- `seq`：按消息类型和 `(device, boot_id)` 独立计数。env、point、os、ack 各自在同一次启动内从 0 开始按该类型消息的产生顺序递增；env 内不按 kind 分段；不允许重复，达到 `4294967295` 后不得回绕或复用。`cmd.seq` 是服务端向目标启动会话发送命令时的命令流序号。
- `t_mono_ms`：设备上行消息的启动后单调毫秒数，同一次启动内单调不减；硬件 32 位计数器必须由板端扩展为 64 位后再填入，不能在报文中回绕或清零。跨重启不能直接比较。point 的 `t_mono_ms` 是消息产生时间，表面温度采样时间看 point 的 `t_ms`。服务端需要时另记接收时间和可选时钟偏移，不由板端填入。
- 重传必须保留原 `seq`；设备上行消息还保留原 `t_mono_ms`，cmd 保留原 `cmd_id`。env 样本的服务端幂等键为 `(device, boot_id, seq)`；point 测点的唯一键为 `(device, boot_id, scan_id, point_id, attempt)`；os、ack 的消息级重复用 `(device, boot_id, seq)` 去重；cmd 由板端按 `cmd_id` 去重，重复命令返回原回执；ack 的状态不得因迟到回执而倒退。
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

## point 测点消息

主题：`ts/v1/{device}/point`

一条 point 消息表示一次扫描中某个地面测点的一次测量尝试。`t_mono_ms` 是消息产生时间，`t_ms` 是表面温度采样时间：

| 字段 | 含义 |
|---|---|
| `scan_id` | 扫描轮次编号，1～4294967295；0 留给台架参考模式 |
| `point_id` | 该轮扫描中的测点编号，0～4294967295 |
| `attempt` | 该测点的测量尝试序号，0～2 |
| `cal_id` | 扫描采用的标定版本，1～4294967295 |
| `x_mm`、`y_mm` | 测点在当前标定地面坐标系中的坐标，单位 mm；契约值为有限数，`x_mm` 在 -3000～3000，`0 < y_mm <= 6000` |
| `t_ms` | 该测点表面温度采样时的设备启动后单调毫秒数 |
| `T_centi` | 表面温度，单位为 0.01°C；int16 存储边界为 -32768～32767，不是传感器量程承诺 |
| `flags` | 读数质量位，定义和 env 相同 |

- `x_mm`、`y_mm` 是点的坐标，不是区域边界长度；schema 的范围是契约的有限存储边界，实际可扫描范围还要按当前标定几何约束。
- 坐标必须是有限数值；schema 范围拒绝超出 `x_mm ∈ [-3000, 3000]`、`0 < y_mm <= 6000` 的值，非有限数值（尤其 Python JSON 解码器可能产生的 NaN/inf）还要由共享语义校验再次检查。
- `T_centi` 是地面表面温度，不是 env 中的空气温度。`T_centi=0` 且 `flags=0` 是合法的 0°C。
- `t_ms` 是表面温度采样时刻，`t_mono_ms` 是消息产生时刻；`t_ms` 不得晚于 `t_mono_ms`。该跨字段关系不在 JSON Schema 中表达，必须由共享语义校验检查。
- INVALID（`flags=1` 或 `3`）时 `T_centi` 必须为 0，仅作占位。
- 服务端测点唯一键为 `(device, boot_id, scan_id, point_id, attempt)`，以保留同一测点的多次读取。

定义：[point.schema.json](point.schema.json)

样例：

- [正常测点 24.12°C](examples/point_surface_temperature.json)
- [合法 0°C](examples/point_zero_celsius.json)
- [无效测点](examples/point_invalid.json)

## os 调度诊断消息

主题：`ts/v1/{device}/os`

本版一条 os 消息只表示一个**已开始并结束**的任务实例的 trace；未执行或跳过的实例不在 v1 的 `task_trace` 中。任务使用 `task` 名称和 `instance` 实例号标识；`release_ms`、`start_ms`、`finish_ms`、`due_ms` 是启动后单调时间轴上的绝对时刻，`wait_ms` 和 `budget_ms` 是时长/额度：

| 字段 | 含义 |
|---|---|
| `task` | 任务类型标识；当前使用 `scheduler`、`sensor`、`algorithm`、`oled`、`input`、`gimbal`、`field_publish`、`network`、`monitor` 等名称 |
| `instance` | 该任务的一次执行实例编号 |
| `release_ms` | 实例被调度器释放（就绪）的时刻 |
| `start_ms` | 实际开始执行的时刻 |
| `finish_ms` | 实际完成的时刻 |
| `due_ms` | 截止时刻 |
| `wait_ms` | 从释放到开始的等待时长 |
| `budget_ms` | 分给该实例的预算额度，不是实际耗时 |
| `reason` | 该已执行实例结束、超时或取消的原因代码/短字符串 |

`release_ms <= start_ms <= finish_ms`、`wait_ms == start_ms - release_ms` 和 `finish_ms <= t_mono_ms` 是共享语义校验的一部分，不由 JSON Schema 表达。`finish_ms > due_ms` 表示超期，是合法诊断结果；`budget_ms` 是预算额度，不是实际耗时，不能假设实际运行时间不超过它。本版 os 只定义 `task_trace`，不包含负载指数、队列深度等汇总；这些字段需等 MonitorTask 的实际上报格式确定后再以新的 `kind` 或新版本加入。

定义：[os.schema.json](os.schema.json)

样例：[单个任务实例 trace](examples/os_task_trace.json)

## cmd 控制命令

主题：`ts/v1/{device}/cmd`

命令使用命令信封，不携带 `t_mono_ms`。`boot_id` 是目标设备的启动会话，`seq` 是服务端命令流序号：

| 字段 | 含义 |
|---|---|
| `cmd_id` | 命令标识，1～64 个字符；同一命令重发时保持不变 |
| `ttl_ms` | 命令有效期，1～600000 ms；不是扫描时长上限 |
| `action` | `start` 或 `stop` |
| `cal_id` | `start` 时要求的标定版本，1～4294967295；`stop` 中忽略 |
| `roi_id` | `start` 时要求的区域标识，1～64 个字符；`stop` 中忽略 |
| `limit_ms` | `start` 时要求的扫描时间上限，1～3600000 ms；`stop` 中忽略 |

- `start` 必须携带 `cal_id`、`roi_id`、`limit_ms`；`stop` 中的这三个字段即使携带也一律忽略，不参与类型、范围、标定或限位判断，缺失或非法值都不得阻塞停止。
- `cmd_id` 在同一目标设备启动会话内唯一，用于去重和回执关联；重复命令只能返回原回执。启动命令不缓存、不重放。
- `roi_id` 只是区域编号，本消息不携带区域坐标或面积；区域几何从哪里读取由后续区域联调确定。
- 当前命令族 `kind` 固定为 `scan`；动作只有 `start`、`stop`。

定义：[cmd.schema.json](cmd.schema.json)

样例：

- [启动扫描](examples/cmd_scan_start.json)
- [停止扫描](examples/cmd_scan_stop.json)

## ack 命令回执

主题：`ts/v1/{device}/ack`

一条 ack 表示设备对某条命令的一次状态回执。`cmd_id` 必须对应原命令：

| 字段 | 含义 |
|---|---|
| `cmd_id` | 被回执的原命令标识 |
| `state` | `accepted`、`running`、`completed`、`canceled` 或 `failed` |
| `reason` | 失败、取消或空闲成功原因；`failed`、`canceled` 以及 `completed` 且没有 `scan_id` 时必须提供 |
| `scan_id` | 命令创建或影响的扫描编号；`running`、`canceled` 时必须提供；`completed` 可以省略（空闲/重复停止的幂等成功回执） |
| `last_point` | 最近完成测点的 `point_id`，不是坐标或温度 |

- 状态只能按接受→运行→完成/取消/失败推进；迟到的旧状态不得回退。
- 回执的 `device`、`boot_id` 必须与命令的目标设备和目标启动会话匹配。
- 对已空闲、从未启动扫描的设备，合法的 `stop` 回执是 `state=completed`、`reason=already_idle`、不带 `scan_id`；不得虚构扫描号，也不得把它报告为 `failed`。重复的停止命令遵循同一幂等成功语义。
- `start` 命令的 `completed` 回执必须带 `scan_id`，`running` 回执也必须带扫描号；schema 不能识别原命令动作，这项跨消息条件由 `validate_ack_against_command` 检查。活动扫描被停止时，`canceled` 仍携带原 `scan_id` 和 `reason`。
- `last_point` 可选，仅用于关联最近完成测点；测点数据仍以 point 消息为准。

定义：[ack.schema.json](ack.schema.json)

样例：

- [已接受](examples/ack_accepted.json)
- [运行中](examples/ack_running.json)
- [已完成](examples/ack_completed.json)
- [已失败](examples/ack_failed.json)
- [已取消](examples/ack_canceled.json)
- [停止空闲成功](examples/ack_stop_completed_idle.json)

## 标定包

标定包不是 MQTT 消息，不使用主题信封，也不携带 `schema`、`seq`、`t_mono_ms` 或 `kind`。它用 `schema_version: "1.0"`、`device_id` 和 `cal_id` 标识一版属于某台设备的标定：

- `cal_id` 当前限制为 1～4294967295，与云台控制接口的 uint32 范围一致；
- `pan`、`tilt` 是两轴各自的脉宽、角度、方向和反向间隙参数；
- `geometry`、`control_points`、`validation_points` 描述地面几何、标定控制点和独立验证点；
- `validation_rmse_mm`、`validation_max_err_mm`、`validation_passed` 反映验证结果；
- `clearance_verified` 为机械间隙是否已确认，未确认时服务端只保存草稿，不允许启用；
- 服务端 validator 还额外检查轴顺序、几何关系、标签唯一性、控制点最小间距和角度范围等 JSON Schema 无法表达的规则。

定义：[calibration.schema.json](calibration.schema.json)

样例：[台架标定包](examples/calibration_bench_v1.json)

服务端实现说明：[标定服务 README](../../server/app/calibration/README.md)

JSON Schema 校验通过只说明结构和字段范围符合契约，不代表照片平面映射、云台几何、独立验证点精度或实物间隙验收通过。

## 共享语义校验

JSON Schema 2020-12 只表达字段类型、范围和条件必填。以下关系必须由 [semantic.py](semantic.py) 在 schema 校验之后检查，不能视为 schema 已覆盖：

- point：`x_mm`、`y_mm` 为有限数值；`t_ms <= t_mono_ms`；
- os：`release_ms <= start_ms <= finish_ms`、`wait_ms == start_ms - release_ms`、`finish_ms <= t_mono_ms`；未执行或跳过的实例不产生 v1 `task_trace`；
- ack 与原 cmd：`cmd_id`、`device`、`boot_id`、`kind` 一致；`start` 命令的 `running`/`completed` 回执必须有 `scan_id`；`stop` 在空闲时的 `completed` 回执必须使用 `reason=already_idle` 且不得虚构扫描号。

整数字段沿用 JSON Schema 的 integer 语义：`124000`、`124000.0`、`1.24e5` 是同一个整数值，语义校验必须对这些等价表述做同样的时间比较，不能因编码形式跳过；布尔值不按整数处理。

可执行入口为 `validate_point_semantics(message)`、`validate_os_semantics(message)` 和 `validate_ack_against_command(command, ack)`；`validate_message_semantics(message)` 用于不需要原命令上下文的 point/os 分发。板端和接入层必须实现等效检查。回归见 [contracts_v1_semantics_test.py](../../tests/host/contracts_v1_semantics_test.py)。

## 校验

在仓库根目录执行：

```powershell
python -m pip install -r tests/host/requirements.txt
python -B tests/host/contracts_v1_test.py
python -B tests/host/contracts_v1_messages_test.py
python -B tests/host/contracts_v1_semantics_test.py
python -B tests/host/calibration_contract_test.py
```

标定服务端测试需要另装 `server/requirements.txt` 依赖后运行：

```powershell
python -m pip install -r server/requirements.txt
python -m pytest tests/host/calibration_server_test.py -v
```

传输层的主题与消息体 `device` 一致性、MQTT 权限、断线重连和真实板端联调见[跨端联调](../../tests/integration/README.md)。

[开发清单](../../TODO.md)

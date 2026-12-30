# 跨端联调

验证设备、代理、服务端与工作台之间的完整流程。

注入断网、重复投递、过期命令和重启，核对回执及数据库。

接入 `contracts/v1` 消息后至少还要核对：

- MQTT 主题 `ts/v1/{device}/{type}` 中的 `{device}` 与消息体 `device` 完全一致；
- env、point、os、ack 的 `seq` 按消息类型和 `(device, boot_id)` 独立递增；同一 `(device, boot_id, seq)` 的重传只入库一次，达到 uint32 上限后不回绕；
- env、point、os、ack 的 `t_mono_ms` 在同一次启动内单调不减，硬件 32 位计数溢出后仍不回绕或清零；cmd 不含 `t_mono_ms`，其 `boot_id` 必须指向目标设备当前启动会话；
- `flags` 含 INVALID 的消息仍形成缺测/异常事件，不能被当作 0 读数丢弃。
- point 以 `(device, boot_id, scan_id, point_id, attempt)` 保留测点和复测；同一测点的 `t_ms` 与消息的 `t_mono_ms` 不混淆；
- cmd 的同一 `cmd_id` 重复投递只执行一次并返回原回执；`start` 必须带齐标定和区域字段，过期命令不能重新启动扫描，`stop` 不能被标定字段缺失阻塞；
- ack 的 `cmd_id`、设备和目标启动会话必须匹配原命令；状态不得从完成/取消/失败倒退，`running`/`completed`/`canceled` 携带 `scan_id`，`failed`/`canceled` 携带 `reason`；
- os 的 `task_trace` 使用同一启动会话内的单调时标，`wait_ms`、`budget_ms` 不当作绝对时刻；负载和队列摘要若后续加入，必须使用新的 `kind` 或版本；
- 标定包的 `cal_id` 在服务端和板端都处于 uint32 范围；应用扫描前核对活动标定版本、几何和机械间隙确认状态。

[开发清单](../../TODO.md)

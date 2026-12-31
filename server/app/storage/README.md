# 遥测存储

`Database` 通过 `server/migrations` 执行版本化 schema；`SingleWriter` 是唯一写线程，将并发调用合并进有界批事务。每条 v1 上行消息先写统一 `events` 游标，再写类型表；失败或唯一键冲突在同一事务中回滚/去重。读取使用独立短连接和 WAL。

环境/OS/ACK 消息按 `(device, boot_id, message_type, seq)` 去重；point 同时按该消息键与契约 point key `(device, boot_id, scan_id, point_id, attempt)` 去重。标定版本继续由已有 `CalibrationStore` 使用单独的 `calibration.db` 管理。

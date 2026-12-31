# MQTT 适配层

主题格式、信封、字段和跨字段校验以 `contracts/v1/*.schema.json` 与 `contracts/v1/semantic.py` 为准。设备上行只接受 env、point、os、ack；cmd 由服务端发往设备。任何 topic/payload device 不匹配、未允许设备、非法 JSON、未知字段或语义错误都会拒绝，MQTT QoS 1 重投由 SQLite 唯一键幂等。

Paho 断线后自动重连；连接回调重新订阅四类上行 topic。命令以同一 `cmd_id` 保持重试身份；尚无 ACK 且 TTL 未到时，重复 API 请求可重发相同 payload，板端按契约对 `cmd_id` 去重并返回原回执。ACK 必须关联相同设备、boot_id 和原命令；状态只前进，不因迟到 ACK 回退。

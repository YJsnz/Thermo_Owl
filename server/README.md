# Thermo_Owl 本机服务端

FastAPI 服务复用 `contracts/v1` 的 MQTT v1 JSON Schema 与语义校验器，并保留现有标定工作台、云台 REST、云台 WebSocket、串口桥接和标定 SQLite store。遥测使用独立的 `server/data/telemetry.db`，不会复用或迁移标定数据库。

## 启动

```powershell
py -m pip install -r server/requirements.txt
Copy-Item server/.env.example server/.env.local
# 编辑 THERMO_ALLOWED_DEVICES、MQTT broker 地址和凭据
py -m uvicorn server.app.main:app --host 127.0.0.1 --port 8000
```

配置由进程环境变量读取；Uvicorn 不会自动读取 `.env.local`。不要把 broker 用户名、密码或控制令牌写入提交文件。`THERMO_MQTT_HOST` 为空或 `THERMO_MQTT_ENABLED=0` 时可离线启动 API 与测试服务。

## MQTT

设备上行主题为 `ts/v1/{device}/env`、`point`、`os`、`ack`；服务端下行命令主题为 `ts/v1/{device}/cmd`。接收端校验主题、允许设备清单、schema、字段语义及设备/主题身份。MQTT 使用 QoS 1；幂等键见 schema migration。客户端使用 Paho 自动重连并在每次连接后重新订阅。

当前 ESP32 仓库没有实现这些 MQTT v1 topic 的端到端设备客户端。本机测试用替身验证服务端行为；必须完成设备端 topic、broker ACL、TLS/凭据和真实 ACK 联调后才能宣称端到端可用。

## API

- `GET /api/v1/health`
- `GET /api/v1/devices`
- `GET /api/v1/env?device=...&after_id=...&limit=...`
- `GET /api/v1/points?device=...&scan_id=...&after_id=...`
- `GET /api/v1/scans?device=...`
- `GET /api/v1/events?after_id=...&device=...`：WebSocket 断线补拉游标。
- `GET /api/v1/replay?device=...&boot_id=...&from_mono_ms=...&through_mono_ms=...`
- `GET /api/v1/experiments` 与 `GET /api/v1/experiments/{csv_name}`
- `POST /api/v1/commands` 与 `GET /api/v1/commands/{device}/{boot_id}/{cmd_id}`
- `WS /api/v1/ws/events?after_id=...&token=...`

命令接口要求设备最近处于在线窗口内、boot_id 与最近设备会话一致，并要求标定工作台的本机控制 token。HTTP 重试应复用相同 `cmd_id` 或 `Idempotency-Key`；尚无 ACK 且命令 TTL 未到时服务端可重发同一 payload，由板端契约去重。缺少独立 field/ROI 几何消息 schema；`/scans` 从 point 消息坐标聚合测点范围，不伪造地块多边形。

## 测试

```powershell
py -m unittest discover -s server/tests -v
```

测试不连接外部 broker。服务端 SQLite 数据库是运行产物，已由 `server/.gitignore` 排除。

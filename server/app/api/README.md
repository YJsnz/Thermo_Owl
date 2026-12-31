# API 与游标

REST 的 `after_id`/`next_cursor` 使用 SQLite `events.event_id`，WebSocket 连接可带 `after_id` 回放当前最多 2000 条积压后进入实时推送。连接队列满时会丢弃较早的内存通知；客户端应比较 event_id，发现缺口后调用 `GET /api/v1/events?after_id=...` 补齐。历史事实始终从 SQLite 获取。

所有 HTTP 请求受既有 loopback 与 same-origin 中间件保护；控制命令和云台 WebSocket 还要求 `thermo_session` cookie 或控制 token。

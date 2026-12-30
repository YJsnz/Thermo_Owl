# 浏览器通信

封装 REST、WebSocket、重连和游标回补。

按设备与启动会话隔离缓存，禁止在浏览器保存模型密钥。

## 当前实现

- [mockEnvironment.js](mockEnvironment.js)：本地生成符合 `contracts/v1/env` 字段约定的模拟环境样本，供环境曲线页面使用。默认预填 15 分钟数据，之后按 1 秒节拍追加；温度/湿度每 3 秒、照度每 1 秒产生一个样本，并周期性模拟 INVALID 与 STALE。
- 真实 REST、WebSocket、重连和游标回补尚未实现。接入时应在数据源层替换模拟实现，页面继续消费相同的字段和 flags 语义。

[开发清单](../../../TODO.md)

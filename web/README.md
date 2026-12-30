<img src="../docs/assets/branding/product-symbol.png" width="64" alt="Thermo_Owl 产品标识">

# web

Vue 工作台。建议按环境曲线、空间地图、调度诊断和实验助手划分视图。统一封装 REST 游标回补和 WebSocket 订阅。

## 当前阶段

- 已建立 Vue 3 + Vite + Vue Router 工程骨架。
- 环境曲线页面使用本地模拟 `env` v1 消息，展示空气温度、相对湿度、照度、STALE/INVALID 质量状态和最近质量事件；具体见[环境曲线说明](src/views/environment/README.md)。
- 当前数据源是 [mockEnvironment.js](src/api/mockEnvironment.js)，页面明确标记为本地模拟数据；FastAPI、MQTT、WebSocket 和真实设备尚未接入。
- 演示截图和环境说明见[模拟演示记录](../traces/web-environment-curve/README.md)。

## 本地运行

需要 Node.js 20.19+ 或 22.12+（以 `package.json` 的 `engines` 为准），以及 npm。依赖版本由 `package-lock.json` 锁定。

```powershell
cd web
npm install
npm run dev
```

如果 PowerShell 禁止执行 `npm.ps1`，可把命令中的 `npm` 换成 `npm.cmd`。

测试与生产构建：

```powershell
npm run test
npm run build
```

[开发清单](../TODO.md)

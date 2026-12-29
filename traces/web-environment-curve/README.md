# Web 环境曲线模拟演示

记录环境曲线页面在本地模拟数据下的首个页面版本。

## 环境与数据

- 日期：2026-12-29
- 页面：`web/`，Vue 3.5.48 + Vite 7.3.8 + ECharts 6.1.0
- Node.js：v22.14.0，npm 10.9.2
- 数据源：`web/src/api/mockEnvironment.js`
- 模拟输入：页面启动预填最近 15 分钟，之后每 1 秒追加；温度/湿度每 3 秒、照度每 1 秒，周期性产生 INVALID 和 STALE 样本
- 截图：默认选中空气温度、5 分钟时间窗

## 复现

```powershell
cd web
npm install
npm run test
npm run build
npm run preview -- --host 127.0.0.1 --port 4173
```

浏览器打开 `http://127.0.0.1:4173/`，进入 `/environment`。

## 截图与边界

![环境曲线模拟页面](preview.png)

截图由无界面 Microsoft Edge 打开本地预览页生成，画面中的数值和事件均来自 `mockEnvironment.js` 的确定性模拟，不是传感器实测数据，也不是服务端回放。

- 截图可核对：环境三量卡片、INVALID 断线、STALE 空心点、质量事件列表、14:51 照度缺测与 14:48 过期记录。
- 未验证：真实 FastAPI/WebSocket 接入、断线补数、设备切换、预测曲线、真实浏览器交互测试和移动端设备矩阵。

[开发清单](../../TODO.md)

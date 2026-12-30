# Web 环境曲线模拟演示

记录环境曲线页面在本地模拟数据下的当前页面版本。

## 环境与数据

- 记录日期：2026-12-30
- 页面：`web/`，Vue 3.5.48 + Vite 7.3.8 + ECharts 6.1.0
- Node.js：v22.14.0，npm 10.9.2
- 数据源：`web/src/api/mockEnvironment.js`
- 模拟输入：页面启动预填最近 15 分钟，之后每 1 秒追加；温度/湿度每 3 秒、照度每 1 秒，周期性产生 INVALID 和 STALE
- 时间窗：5 分钟、30 分钟、2 小时；原始历史保留 2 小时；24 小时时间窗待接入服务端历史后提供
- 截图：2026-12-30 10:41 由无界面 Microsoft Edge 打开 Vite 开发服务器页面生成；默认选中空气温度、5 分钟时间窗

## 复现

```powershell
cd web
npm install
npm run test
npm run build
npm run dev -- --host 127.0.0.1 --port 5173
```

浏览器打开 `http://127.0.0.1:5173/`，进入 `/environment`。

## 截图与边界

![环境曲线模拟页面](preview.png)

截图中的数值和事件均来自 `mockEnvironment.js` 的确定性模拟，不是传感器实测数据，也不是服务端回放。

- 截图可核对：环境三量卡片、INVALID 断线、STALE 空心点、孤立有效点图例、质量事件列表和新的时间窗选项。
- 当前验证：前端 3 个测试文件、15 项测试通过；生产构建成功，环境页 ECharts 懒加载 chunk 约 515 KB。
- 契约回归：`python -B tests/host/contracts_v1_test.py` 输出 `contracts v1 env: OK (122 cases)`。
- 未验证：24 小时窗口、真实 FastAPI/WebSocket/MQTT 接入、断线补数、设备切换、预测曲线、自动化的浏览器交互测试和移动端/多浏览器矩阵。

[开发清单](../../TODO.md)

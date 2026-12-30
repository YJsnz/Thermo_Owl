# 标定服务与云台光学标定控制台

基于 **FastAPI + WebSocket + SQLite** 实现云台地面 3×3 射线-平面单应标定服务与本地 Web 标定工作台：

- `solver.py`：4+1 点（4 顺时针角点 + 可选中心点）SVD/DLT 求解 3×3 射线-平面单应矩阵与最优 `tilt_ref`，自动消除安装高度、偏左偏右、机座侧倾及角度插值外鼓，并提供 2 点独立验证 RMSE/最大误差门禁（未通过禁止启用）。
- `store.py`：SQLite 持久化历次 `cal_id` 标定版本（默认保存于 `server/data/calibration.db`，已纳入 `.gitignore`）。
- `serial_bridge.py`：线程安全 ESP32 串口桥（支持真实 `COMx @ 115200` 与内置无硬件 `MOCK` 模拟），内置 1.5s 自动 `PING` 心跳、单调递增 `ARM` 会话号及断连自动补发 `STOP`。
- `router.py` / `static/`：提供 REST API、20Hz 低延迟瞄准 WebSocket（`/api/v1/ws/gimbal`）与精密光学风格单页控制台（虚拟摇杆、靶场拖拽瞄准、`WASD`/方向键连发、4+1 点标定、快捷演示及实时串口终端）。

## 启动与测试

```powershell
# 安装依赖
python -m pip install -r server/requirements.txt

# 启动本地标定工作台（默认 http://127.0.0.1:8000）
python -m uvicorn server.app.main:app --host 127.0.0.1 --port 8000

# 运行契约与服务端测试
python -B tests/host/calibration_contract_test.py
python -m pytest tests/host/calibration_server_test.py -v
```

> **安全提示**：Web 控制台上的 `STOP` / `ESC` 仅撤去舵机 PWM 并解除授权，**不会切断外接常亮激光头电源**，实物操作须保留独立物理开关并做好眼部防护。

[开发清单](../../../TODO.md)

# 服务端实验统计

`metrics.py` 是 CSV 指标的唯一计算实现；`experiments/analyze.py` CLI 与 FastAPI 查询都调用它。duration、context switch 和 preempt 从 sidecar 读取。仿真时长边界仍未终结的作业标记 censored；按 M2 §5.5，Miss/OVERRUN 分母仍是全部已释放作业，censored 数另行披露；完成响应/等待只统计 COMPLETE。

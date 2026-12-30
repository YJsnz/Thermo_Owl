# ADS 离散事件实验

在项目根目录执行 `scripts\run_experiments.bat`：脚本编译所需目标（缺少 `build\sim_main.exe` 时）、按 FIFO/FP/EDF/ADS 运行已核对的 S2 配置，并输出 CSV 与指标汇总。

当前仅有已核对的 `configs/task_set_s2_medium.json`。S1/S3/S4 的任务参数尚无核对依据，因此本流水线不生成这些场景。

每个 `{scenario}_{policy}_seed{seed}.csv` 按 `docs/调度实验方案.md §5.1` 每个作业一行。配套 `.metrics.csv` 保存仿真时长、共享调度核心的 context switch 计数和逻辑 PREEMPT 数，供分析器准确计算全局指标。重新运行相同配置会覆盖结果。

本次实验约定：首次释放相位均为 0；执行需求按整数毫秒离散均匀抽取，区间为 `[ceil(0.6 × effective_budget), effective_budget]`，包含预算端点；随机数由配置 seed 初始化。执行量等于有效预算时，按公共调度核心既定语义记为 OVERRUN。该约定用于本次可复现实验，Q7/Q8 尚未成为设计定稿。

分析器也可单独运行：

```powershell
py -m experiments.analyze experiments\results
```

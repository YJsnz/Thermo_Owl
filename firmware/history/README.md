# firmware/history

保存有限长度的环境历史和 M4 摘要，保留无效样本造成的曲线缺口。

`temperature_history.c` 提供 120 条原始样本环形缓存、确定性模拟序列和指定时间桶的首尾及极值摘要。

`multilevel_history.{h,c}` 实现 L0（3s）/ L1（15s）/ L2（60s）/ L3（720s）四级固定容量时间边界 M4 长期摘要（每级 120 个已封闭桶 + 1 个活动桶，最多可查询 121 个桶）。每次 `Push` 同步更新四级活动桶，保证最新极值与缺口立即可见；保留首/尾/最小/最大原始时间戳、合法 `0.00°C` 与负温，并将无效样本与跨槽跳变标记为 `has_gap`。注意：`sizeof(OwlMultiHistory)` 在典型 32 位 ABI 下约 23 KB，板端接入时应静态或受控堆分配，避免直接放在小任务栈上。

## 主机验证

```powershell
gcc -std=c11 -O2 -Wall -Wextra -Werror -Ifirmware/history tests/host/multilevel_history_test.c firmware/history/multilevel_history.c -o "$env:TEMP\multilevel_history_test.exe"
& "$env:TEMP\multilevel_history_test.exe"
```

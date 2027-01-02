# firmware/ads

根据时间、任务表和负载反馈计算释放、预算与分片许可。时钟由调用者传入。

## ADS v2 可选增强（向后兼容）

默认 `ads_params_t.flags = 0` 时完全保留原 M2-1C 行为（通过全部 5544 项历史回归检查）。通过 `ads_params_init_enhanced(&cfg)` 或位掩码 `ADS_FLAG_*` 可按需开启三项增强：

- `ADS_FLAG_MEASURED_UTIL`：在 `load_stats_t` 中新增窗口实测利用率 `measured_util_pm` 与 `high_miss_jobs`，并使用整数 EWMA（`ewma_alpha_pct`，默认 `25%`）驱动反馈与恢复，避免静态配置利用率卡死恢复。
- `ADS_FLAG_ELASTIC_GRADED`：轻度过载时仅按优先级从低到高弹性压缩 `CRIT_LOW`（保活不丢流）；重度过载（`>= severe_miss_th_pm` 或 `high_miss_jobs > 0` 或不可再压缩）才逐个抑制；恢复时按优先级**降序**优先拉回较重要任务。
- `ADS_FLAG_EDF_VD`：正常模式下为 `CRIT_HIGH` 赋予缩放虚拟截止时间（`vd_scale_pct`，默认 `75%`），提前保护高关键度任务；一旦发生 `CRIT_HIGH` 超时/超预算或重度过载，立即切入 HI 模式恢复真实截止时间并重建堆。

仿真工具支持直接对比 `ads`（原版）与 `ads_v2`（增强版）：

```text
sim_main <fifo|fp|edf|ads|ads_v2> <config.json> <output.csv>
```

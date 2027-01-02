# firmware/ads

根据时间、任务表和负载反馈计算释放、预算与分片许可。时钟由调用者传入。

## ADS v2 可选增强（独立配置接口，完全向后兼容）

`ads_params_t` 保持原始 12 字段不变，确保所有旧调用方和 `scripts/build_windows.bat` 在严格 `-Wall -Wextra -Werror` 下零警告通过。默认 `v2_cfg.flags = 0` 时完全保留原 M2-1C 行为（通过全部 5544 项历史回归检查）。

通过独立接口 `ads_v2_config_init_default(&v2)` + `scheduler_set_ads_v2_config(s, &v2)` 可按需启用三项增强（须在 `ops->init()` 之后、首次 `on_release()` 之前调用，晚期调用返回 `OWL_ERR_STATE`；目前为离线策略模块，`sched_bringup` 仍默认使用原版 `ADS`）：

- `ADS_FLAG_MEASURED_UTIL`：在 `load_stats_t` 中新增窗口忙占比估计 `measured_util_pm`（仿真中为虚拟 CPU 忙占比，桥接层中为回调壁钟估计）与 `high_miss_jobs`，并使用整数 EWMA（`ewma_alpha_pct`，默认 `25%`）驱动反馈与恢复；异常撤销作业改用 `scheduler_abort_job()`，不再向执行时间累加 `UINT32_MAX`。
- `ADS_FLAG_ELASTIC_GRADED`：轻度过载时仅按优先级从低到高弹性压缩 `CRIT_LOW`（保活不丢流）；重度过载（`>= severe_miss_th_pm` 或 `high_miss_jobs > 0` 或不可再压缩）才逐个抑制；恢复时按优先级**降序**优先拉回较重要任务。
- `ADS_FLAG_EDF_VD`：受 EDF-VD 启发的混合关键度保护模式：LC 模式下为 `CRIT_HIGH` 赋予缩放虚拟截止时间（`vd_scale_pct`，默认 `75%`）；一旦发生 `CRIT_HIGH` 超时/超预算/覆盖违约或重度过载，立即切入 HI 模式，**抑制并丢弃就绪堆中的 `CRIT_LOW` 作业**、将剩余作业恢复为真实截止时间并重建堆，且在 HI 模式下优先调度高关键度任务；仅在无活跃 `CRIT_HIGH` 作业且连续低负载达标后退出 HI 模式。

仿真工具支持直接对比 `ads`（原版）与 `ads_v2`（增强版，CSV 与标准输出均明确标记 `ads_v2` 及参数/种子）：

```text
sim_main <fifo|fp|edf|ads|ads_v2> <config.json> <output.csv>
```

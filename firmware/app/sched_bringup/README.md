# 九线程 ADS 调度上板启动工程（BearPi-HM_Nano / Hi3861）

本目录用于验证 **真 9 线程 Runtime + ADS 调度桥接 + OpenHarmony CMSIS-RTOS2 OSAL** 在 Hi3861 开发板上的编译、启动、稳定性与串口统计输出。

## 编译与烧录

在已配置 BearPi-HM_Nano SDK 与工具链的 Linux 环境中执行：

```bash
bash firmware/app/sched_bringup/build-sdk.sh /path/to/bearpi
```

脚本会临时将源码复制到 `sample/thermo_sched_bringup/` 并编译生成：

```text
out/BearPi-HM_Nano/Hi3861_wifiiot_app_allinone.bin
```

退出时自动恢复 SDK 原有的 `sample/BUILD.gn`。

## 切换调度策略对照

默认使用 `SCHED_ADS`。如需对比 `SCHED_FIFO`、`SCHED_FIXED_PRIO`、`SCHED_EDF`，在 [BUILD.gn](BUILD.gn) 的 `defines` 中追加：

```gn
defines = [
  "THERMO_OWL_OPENHARMONY",
  "THERMO_OWL_SCHED_POLICY=SCHED_EDF",
]
```

## 串口预期输出

启动后每秒由 `MonitorTask` 输出一次调度统计：

```text
[  1000][INFO][sched] win=5 adm=38 rej=0 cb=37 cmp=37 miss=0 ovr=0 p_miss=0 p_ovr=0 c_miss=0 c_ovr=0 cfg_util_pm=850 temp_mc=24100
```

- `win`：已结算的 ADS 反馈窗口数
- `adm` / `rej`：经 `pick_next()` 放行 / 过载抑制拒绝次数
- `cb` / `cmp`：真实回调结束次数 / 核心发出 `LOG_EVT_COMPLETE` 的正常完成次数（超预算或违约作业计入 `cb`，不计入 `cmp`）
- `miss` / `ovr`：累计截止期违约与超预算次数
- `p_miss` / `p_ovr`：上一已结算窗口的违约与超预算次数
- `c_miss` / `c_ovr`：当前未结算窗口的违约与超预算次数
- `cfg_util_pm`：当前配置预算利用率（配置 `budget/period` 之和，千分比，`850` 表示 `0.85`；非实测 CPU 利用率）

> 说明：当前执行粒度为单次完整回调（非函数内抢占）；`exec_ms` 为壁钟耗时（含抢占与阻塞），不作为实际 CPU 服务量。

## 当前边界

- `SensorTask` 暂用周期仿真温度数据（24.0~26.0°C），硬件接线完成后可直接替换为 DHT11 / BH1750 驱动调用。
- 尚未在真实 Hi3861 SDK 环境交叉编译与烧录实测。

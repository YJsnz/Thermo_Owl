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
[  1000][INFO][sched] win=5 adm=38 rej=0 cmp=37 miss=0 ovr=0 util=850 temp_mc=24100
```

- `win`：已处理的 ADS 反馈窗口数
- `adm` / `rej`：放行 / 过载抑制拒绝次数
- `cmp`：已完成作业次数
- `miss` / `ovr`：当前窗口截止期违约与超预算次数
- `util`：当前有效利用率（千分比，`850` 表示 `0.85`）

## 当前边界

- `SensorTask` 暂用周期仿真温度数据（24.0~26.0°C），硬件接线完成后可直接替换为 DHT11 / BH1750 驱动调用。
- 尚未在真实 Hi3861 SDK 环境交叉编译与烧录实测。

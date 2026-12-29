# config

Thermo_Owl 仓库级集中调参目录，便于在不散落修改业务源码的情况下统一调整算法与实验参数。

## 文件说明
- `thermo_owl_config.h`：C/C++ 公共调参头文件，所有宏均带 `#ifndef` 保护（支持通过编译参数 `-DOWL_CFG_...` 临时覆盖做对照实验）。

## 当前已接入模块
1. **二维温度卡尔曼滤波器**（`firmware/signal/kalman_temp.{h,c}`）：`OWL_CFG_KF_*`
   - 想更稳/更平滑：调小 `OWL_CFG_KF_Q` 或调大 `OWL_CFG_KF_R_BASE`
   - 想响应更快：调大 `OWL_CFG_KF_Q` 或 `OWL_CFG_KF_Q_BOOST_SCALE`
   - 想更严格抑制单次毛刺：调小 `OWL_CFG_KF_NIS_OUTLIER_THRESH` 或调大 `OWL_CFG_KF_OUTLIER_R_SCALE`
2. **30s / 60s 预测与对照评估**（`firmware/signal/forecast_eval.{h,c}`）：`OWL_CFG_FCAST_*`
   - 调整线性回归窗口 `OWL_CFG_FCAST_LINREG_WINDOW_MS`、采样周期与评估时域。

## 后续扩展约定
- 统一使用 `OWL_CFG_<MODULE>_<PARAM>` 命名，并注明单位、有效范围和参数类别（硬件限制 / 实验初值 / 实测统计）。
- 涉及云台限位、看门狗等安全参数时，模块内仍须保留运行时边界检查。

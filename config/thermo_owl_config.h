#ifndef OWL_THERMO_OWL_CONFIG_H
#define OWL_THERMO_OWL_CONFIG_H

/*
 * Thermo_Owl 集中调参配置文件
 *
 * 使用原则（对照 docs/Thermo_Owl_技术设计说明书.md 第 01 节）：
 * - 参数分三类管理：硬件限制、实验初值、实测统计。
 * - 所有宏均支持在编译选项中通过 -DOWL_CFG_... 覆盖，便于主机对比实验。
 * - 修改调参后请重新运行对应主机回归测试，并在实验记录中注明参数版本。
 */

/* 有效空气温度物理边界，单位：°C。
 * 拒绝超出物理范围的有限大数（如 DBL_MAX），防止 MAE/RMSE 计算溢出为 inf。 */
#ifndef OWL_CFG_TEMP_MIN_C
#define OWL_CFG_TEMP_MIN_C (-50.0)
#endif

#ifndef OWL_CFG_TEMP_MAX_C
#define OWL_CFG_TEMP_MAX_C 150.0
#endif

/* ==========================================================================
 * 一、二维温度卡尔曼滤波器（firmware/signal/kalman_temp.{h,c}）
 * ========================================================================== */

/* 过程噪声强度 q，单位：°C² / s³（连续白噪声加速度模型，实验初值）。
 * 调大：对真实升温/降温响应更快，但曲线波动略增；
 * 调小：曲线更平滑，但面对突发阶跃变化会有滞后。 */
#ifndef OWL_CFG_KF_Q
#define OWL_CFG_KF_Q 1e-4
#endif

/* 基础测量方差 R，单位：°C²（默认 0.25 对应约 0.5°C 标准差，DHT11 级别）。
 * 调大：更信任模型预测、抗噪更强；
 * 调小：更贴近当前传感器原始读数。 */
#ifndef OWL_CFG_KF_R_BASE
#define OWL_CFG_KF_R_BASE 0.25
#endif

/* 初始温度方差 P0[0][0]，单位：°C²（实验初值，> 0）。 */
#ifndef OWL_CFG_KF_P0_TEMP
#define OWL_CFG_KF_P0_TEMP 1.0
#endif

/* 初始变化率方差 P0[1][1]，单位：(°C/s)²（实验初值，> 0）。 */
#ifndef OWL_CFG_KF_P0_VEL
#define OWL_CFG_KF_P0_VEL 0.05
#endif

/* 单次创新 NIS 门限（r² / S，无量纲；9.0 约对应单轴 3σ）。
 * 超过此门限判定为可疑毛刺（suspect=1），仅在本次更新放大 R。 */
#ifndef OWL_CFG_KF_NIS_OUTLIER_THRESH
#define OWL_CFG_KF_NIS_OUTLIER_THRESH 9.0
#endif

/* 可疑毛刺时对 R 的放大倍数（必须 >= 1.0）。
 * 调大：对单次离群值抑制更彻底。 */
#ifndef OWL_CFG_KF_OUTLIER_R_SCALE
#define OWL_CFG_KF_OUTLIER_R_SCALE 25.0
#endif

/* 连续同向创新或 CUSUM 提示时对 q 的放大倍数（必须 >= 1.0）。
 * 用于避免把真实升温/降温长期当作离群值拒收。 */
#ifndef OWL_CFG_KF_Q_BOOST_SCALE
#define OWL_CFG_KF_Q_BOOST_SCALE 25.0
#endif

/* 两次采样允许的最大间隔 dt，单位：秒。超过则安全重置并累计 error_count。 */
#ifndef OWL_CFG_KF_MAX_DT_S
#define OWL_CFG_KF_MAX_DT_S 60.0
#endif

/* 连续多少次同向创新后触发 q 放大（>= 1）。 */
#ifndef OWL_CFG_KF_CONSEC_BOOST_COUNT
#define OWL_CFG_KF_CONSEC_BOOST_COUNT 3u
#endif

/* 连续缺测多少次后判定为断线（>= 1）；恢复后自动重初始化。 */
#ifndef OWL_CFG_KF_MAX_MISSING
#define OWL_CFG_KF_MAX_MISSING 3u
#endif

/* 是否要求同时满足“连续同向创新”与“CUSUM 提示”才放大 q：
 * 0 = 独立模式（任一满足即放大，默认）；1 = 严格联动模式（需与 CUSUM 同向确认）。 */
#ifndef OWL_CFG_KF_REQUIRE_CUSUM_FOR_BOOST
#define OWL_CFG_KF_REQUIRE_CUSUM_FOR_BOOST 0u
#endif

/* ==========================================================================
 * 二、30s / 60s 温度预测与对照评估（firmware/signal/forecast_eval.{h,c}）
 * ========================================================================== */

/* 默认期望采样周期，单位：ms（用于 ±半采样周期 配对真值）。 */
#ifndef OWL_CFG_FCAST_SAMPLE_PERIOD_MS
#define OWL_CFG_FCAST_SAMPLE_PERIOD_MS 2000u
#endif

/* 线性回归（LINREG）历史滑动窗口时长，单位：ms（默认 60 秒）。 */
#ifndef OWL_CFG_FCAST_LINREG_WINDOW_MS
#define OWL_CFG_FCAST_LINREG_WINDOW_MS 60000u
#endif

/* 预测评估等待槽容量：2s 周期同时登记 30s+60s 稳态需 ~47 槽，1s 周期需 ~92 槽。
 * 默认 128 槽可覆盖 1s~2s 持续登记并留有余量；溢出时计入 dropped_count。 */
#ifndef OWL_CFG_FCAST_MAX_PENDING
#define OWL_CFG_FCAST_MAX_PENDING 128u
#endif

/* 线性回归历史环形缓存容量：默认 128 点，覆盖 1s 采样 × 60s 窗口。 */
#ifndef OWL_CFG_FCAST_LINREG_CAP
#define OWL_CFG_FCAST_LINREG_CAP 128u
#endif

/* 短/长两个预测评估时域，单位：秒（必须满足 0 < SHORT < LONG <= 86400）。 */
#ifndef OWL_CFG_FCAST_HORIZON_SHORT_S
#define OWL_CFG_FCAST_HORIZON_SHORT_S 30u
#endif

#ifndef OWL_CFG_FCAST_HORIZON_LONG_S
#define OWL_CFG_FCAST_HORIZON_LONG_S 60u
#endif

/* ==========================================================================
 * 三、热场重建与露点风险（firmware/field/thermal_field.{h,c}）
 * ========================================================================== */

/* 默认地面扫描与热场重建世界坐标范围，单位：mm（实验初值）。 */
#ifndef OWL_CFG_FIELD_X_MIN_MM
#define OWL_CFG_FIELD_X_MIN_MM (-500.0)
#endif

#ifndef OWL_CFG_FIELD_X_MAX_MM
#define OWL_CFG_FIELD_X_MAX_MM 500.0
#endif

#ifndef OWL_CFG_FIELD_Y_NEAR_MM
#define OWL_CFG_FIELD_Y_NEAR_MM 300.0
#endif

#ifndef OWL_CFG_FIELD_Y_FAR_MM
#define OWL_CFG_FIELD_Y_FAR_MM 1300.0
#endif

/* 样本质量评分衰减尺度：时间 tau(s)、方差 v0(°C²)、覆盖面积 A0(mm²)。 */
#ifndef OWL_CFG_FIELD_TAU_S
#define OWL_CFG_FIELD_TAU_S 120.0
#endif

#ifndef OWL_CFG_FIELD_V0_C2
#define OWL_CFG_FIELD_V0_C2 0.25
#endif

#ifndef OWL_CFG_FIELD_A0_MM2
#define OWL_CFG_FIELD_A0_MM2 40000.0
#endif

/* 质量加权 IDW 正则项 eps(mm)，缓解牛眼伪影并避免除零。 */
#ifndef OWL_CFG_FIELD_EPS_MM
#define OWL_CFG_FIELD_EPS_MM 30.0
#endif

/* 插值支持半径(mm)与有效邻居数量区间 [min, max]。 */
#ifndef OWL_CFG_FIELD_SUPPORT_RADIUS_MM
#define OWL_CFG_FIELD_SUPPORT_RADIUS_MM 450.0
#endif

#ifndef OWL_CFG_FIELD_MIN_NEIGHBORS
#define OWL_CFG_FIELD_MIN_NEIGHBORS 4u
#endif

#ifndef OWL_CFG_FIELD_MAX_NEIGHBORS
#define OWL_CFG_FIELD_MAX_NEIGHBORS 8u
#endif

/* 最小有效权重和；低于此值保留未知（掩码=0）。 */
#ifndef OWL_CFG_FIELD_MIN_WEIGHT_SUM
#define OWL_CFG_FIELD_MIN_WEIGHT_SUM 1e-9
#endif

/* 表面温度样本允许的最大样本龄，单位：秒。超过则拒绝参与重建与精确命中。 */
#ifndef OWL_CFG_FIELD_MAX_AGE_S
#define OWL_CFG_FIELD_MAX_AGE_S 600.0
#endif

/* 结露关注带宽，单位：°C（margin <= band 为关注带，margin < 0 为结露风险）。 */
#ifndef OWL_CFG_FIELD_DEW_WATCH_BAND_C
#define OWL_CFG_FIELD_DEW_WATCH_BAND_C 2.0
#endif

/* ==========================================================================
 * 四、视场足迹与二阶段扫描调度（firmware/field/scan_planner.{h,c}）
 * ========================================================================== */

/* 红外传感器圆锥全视场角（度）与掠射角拒绝门限（度）。 */
#ifndef OWL_CFG_SCAN_FOV_FULL_DEG
#define OWL_CFG_SCAN_FOV_FULL_DEG 10.0
#endif

#ifndef OWL_CFG_SCAN_MAX_GRAZING_DEG
#define OWL_CFG_SCAN_MAX_GRAZING_DEG 85.0
#endif

/* 默认云台光学中心离地高度（mm）。 */
#ifndef OWL_CFG_SCAN_HEIGHT_MM
#define OWL_CFG_SCAN_HEIGHT_MM 750.0
#endif

/* 四分加密停止阈值：子中心间距 < ratio * 足迹长度 L 时停止细分。 */
#ifndef OWL_CFG_SCAN_QUAD_MIN_SPACING_RATIO
#define OWL_CFG_SCAN_QUAD_MIN_SPACING_RATIO 0.5
#endif

/* 二阶段复测评分权重（S = wG*G + wD*D + wU*U + wA*A，无历史时去掉 D 重归一）。 */
#ifndef OWL_CFG_SCAN_W_GRAD
#define OWL_CFG_SCAN_W_GRAD 0.35
#endif

#ifndef OWL_CFG_SCAN_W_HIST
#define OWL_CFG_SCAN_W_HIST 0.30
#endif

#ifndef OWL_CFG_SCAN_W_UNCERT
#define OWL_CFG_SCAN_W_UNCERT 0.20
#endif

#ifndef OWL_CFG_SCAN_W_AGE
#define OWL_CFG_SCAN_W_AGE 0.15
#endif

/* 优先级分母成本下限（ms），避免除零。 */
#ifndef OWL_CFG_SCAN_COST_EPS_MS
#define OWL_CFG_SCAN_COST_EPS_MS 1.0
#endif

/* ==========================================================================
 * 五、后续模块扩展约定
 * - 统一命名：OWL_CFG_<MODULE>_<PARAM_NAME>
 * - 建议后续逐步接入：CUSUM（OWL_CFG_CUSUM_*）、云台校准（OWL_CFG_GIMBAL_*）等。
 * - 涉及机械限位与安全参数时，不得仅靠宏跳过运行时校验。
 * ========================================================================== */

#endif

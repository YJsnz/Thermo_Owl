#ifndef OWL_KALMAN_TEMP_H
#define OWL_KALMAN_TEMP_H

#include <stdint.h>

typedef struct {
    double q;                    /* Continuous white-noise acceleration intensity (degC^2 / s^3) */
    double r_base;               /* Base measurement variance (degC^2) */
    double p0_temp;              /* Initial temperature variance (degC^2) */
    double p0_vel;               /* Initial slope variance ((degC/s)^2) */
    double nis_outlier_thresh;   /* NIS threshold for single-sample outlier R inflation */
    double outlier_r_scale;      /* Multiplier applied to R on suspect outlier (>= 1.0) */
    double q_boost_scale;        /* Multiplier applied to q on sustained drift/CUSUM (>= 1.0) */
    double max_dt_s;             /* Max accepted sample interval before safe reset */
    uint8_t consec_boost_count;  /* Consecutive same-sign innovations to boost q */
    uint8_t max_missing;         /* Consecutive missing samples before disconnect */
    uint8_t require_cusum_for_q_boost; /* 0: OR (standalone), 1: AND (strict CUSUM) */
} OwlKalmanTempConfig;

typedef struct {
    double raw_temp_c;
    double est_temp_c;
    double est_vel_c_s;
    double innovation_c;
    double nis;
    double r_eff;
    double q_eff;
    uint8_t suspect;
    uint8_t q_boosted;
    uint8_t reinitialized;
    uint8_t reset_on_error;
} OwlKalmanStepResult;

typedef struct {
    OwlKalmanTempConfig cfg;
    uint8_t initialized;
    uint8_t disconnected;
    uint8_t missing_count;
    int8_t last_innov_sign;
    uint8_t same_sign_count;
    uint32_t last_ts_ms;
    uint32_t error_count;
    double temp_c;               /* x[0]: T in degC */
    double vel_c_s;              /* x[1]: v in degC/s */
    double p00;
    double p01;
    double p11;
} OwlKalmanTemp;

#ifdef __cplusplus
extern "C" {
#endif

void OwlKalmanTempConfigDefault(OwlKalmanTempConfig *cfg);

/* Returns 0 on success, -1 on NULL or invalid/non-finite configuration. */
int OwlKalmanTempInit(OwlKalmanTemp *kf, const OwlKalmanTempConfig *cfg);

void OwlKalmanTempReset(OwlKalmanTemp *kf);

/*
 * Updates the 2D Kalman estimator with a valid temperature sample (0.0 degC and negative
 * values are valid). Set cusum_hint != 0 when an external change detector corroborates a
 * real step/drift so q is boosted.
 * Returns 0 on success, -1 on invalid arguments / unrecoverable state reset.
 */
int OwlKalmanTempUpdate(OwlKalmanTemp *kf,
                        uint32_t now_ms,
                        double temp_c,
                        int cusum_hint,
                        OwlKalmanStepResult *out_res);

/*
 * Handles a missing sample at now_ms. Performs limited prediction up to cfg.max_missing;
 * once exceeded, marks disconnected = 1 so the next valid sample re-initializes.
 */
int OwlKalmanTempStepMissing(OwlKalmanTemp *kf, uint32_t now_ms);

/*
 * Computes horizon forecast from current state:
 *   T_pred(h)   = T + h * v
 *   Var_pred(h) = P00 + 2*h*P01 + h^2*P11 + q*h^3/3
 */
int OwlKalmanTempPredict(const OwlKalmanTemp *kf,
                         double horizon_s,
                         double *out_temp_c,
                         double *out_var_c2);

#ifdef __cplusplus
}
#endif

#endif

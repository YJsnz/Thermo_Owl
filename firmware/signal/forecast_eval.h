#ifndef OWL_FORECAST_EVAL_H
#define OWL_FORECAST_EVAL_H

#include <stdint.h>
#include "../../config/thermo_owl_config.h"

#define OWL_FCAST_HORIZON_COUNT 2u /* short and long horizons */
#define OWL_FCAST_MODEL_COUNT   3u
#define OWL_FCAST_MAX_PENDING   OWL_CFG_FCAST_MAX_PENDING
#define OWL_FCAST_LINREG_CAP    OWL_CFG_FCAST_LINREG_CAP

#if !defined(__cplusplus) && defined(__STDC_VERSION__) && __STDC_VERSION__ >= 201112L
_Static_assert(OWL_FCAST_MAX_PENDING >= 2u && OWL_FCAST_MAX_PENDING <= 4096u,
               "OWL_CFG_FCAST_MAX_PENDING must be in [2, 4096]");
_Static_assert(OWL_FCAST_LINREG_CAP >= 2u && OWL_FCAST_LINREG_CAP <= 4096u,
               "OWL_CFG_FCAST_LINREG_CAP must be in [2, 4096]");
#endif

typedef enum {
    OWL_FCAST_HOLD   = 0, /* Hold latest valid reading */
    OWL_FCAST_LINREG = 1, /* 60 s ordinary least-squares linear fit */
    OWL_FCAST_KALMAN = 2, /* 2D Kalman prediction T + h*v */
} OwlForecastModel;

typedef struct {
    uint32_t matched_count;
    uint32_t missed_count;
    uint32_t dropped_count;
    double abs_err_sum;
    double sq_err_sum;
} OwlForecastStats;

typedef struct {
    uint32_t horizon_s;
    uint32_t model_version;
    uint32_t issued_ms;
    uint32_t target_ms;
    double pred_c[OWL_FCAST_MODEL_COUNT];
    uint8_t active;
} OwlForecastEntry;

typedef struct {
    uint32_t ts_ms;
    double temp_c;
} OwlForecastHistPoint;

typedef struct {
    uint32_t sample_period_ms;
    uint32_t linreg_window_ms;
    OwlForecastHistPoint hist[OWL_FCAST_LINREG_CAP];
    uint32_t hist_head;
    uint32_t hist_count;
    uint8_t has_last_push_ts;
    uint32_t last_push_ts_ms;
    uint8_t has_last_observe_ts;
    uint32_t last_observe_ts_ms;
    OwlForecastEntry pending[OWL_FCAST_MAX_PENDING];
    OwlForecastStats stats[OWL_FCAST_HORIZON_COUNT][OWL_FCAST_MODEL_COUNT];
} OwlForecastEval;

typedef struct {
    uint32_t matched_count;
    uint32_t missed_count;
    uint32_t dropped_count;
    double coverage;
    double mae;
    double rmse;
} OwlForecastMetrics;

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 0 on success, -1 on invalid arguments. */
int OwlForecastEvalInit(OwlForecastEval *ev, uint32_t sample_period_ms);

/* Records a valid sample in the 60s linear regression history window. */
int OwlForecastEvalPushSample(OwlForecastEval *ev, uint32_t now_ms, double temp_c);

/* Computes 60s linear regression prediction; falls back to hold when time variance == 0. */
int OwlForecastEvalLinregPredict(const OwlForecastEval *ev,
                                 uint32_t now_ms,
                                 double hold_temp_c,
                                 double horizon_s,
                                 double *out_pred_c);

/*
 * Registers a forecast BEFORE ground truth arrives.
 * horizon_s must be 30 or 60.
 */
int OwlForecastEvalRegister(OwlForecastEval *ev,
                            uint32_t now_ms,
                            uint32_t horizon_s,
                            uint32_t model_version,
                            double hold_pred_c,
                            double linreg_pred_c,
                            double kalman_pred_c);

/*
 * Matches pending entries whose |now_ms - target_ms| <= sample_period_ms / 2
 * and marks expired entries (> target_ms + sample_period_ms / 2) as missed.
 */
int OwlForecastEvalObserveValid(OwlForecastEval *ev, uint32_t now_ms, double actual_temp_c);

/* Marks expired pending entries as missed when no valid sample arrives. */
void OwlForecastEvalAdvanceTime(OwlForecastEval *ev, uint32_t now_ms);

int OwlForecastEvalGetMetrics(const OwlForecastEval *ev,
                              uint32_t horizon_s,
                              OwlForecastModel model,
                              OwlForecastMetrics *out_metrics);

/* Selects the model with lowest matured MAE for the given horizon. */
int OwlForecastEvalSelectBest(const OwlForecastEval *ev,
                              uint32_t horizon_s,
                              OwlForecastModel *out_best);

#ifdef __cplusplus
}
#endif

#endif

#ifndef OWL_OLED_PAGES_H
#define OWL_OLED_PAGES_H

#include <stddef.h>
#include <stdint.h>
#include "oled_curve.h"
#include "input_task.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Physical range bounds accepted by the 128x64 OLED renderer. */
#define OWL_OLED_TEMP_MIN_CENTI_C  (-5000)   /* -50.0 C */
#define OWL_OLED_TEMP_MAX_CENTI_C  (12500)   /* 125.0 C */
#define OWL_OLED_RH_MIN_PCT        0
#define OWL_OLED_RH_MAX_PCT        100
#define OWL_OLED_LUX_MAX           100000
#define OWL_OLED_SIGMA_MAX_CENTI_C 10000     /* 100.0 C */

typedef struct {
    uint32_t sec;
    int32_t val;          /* centi-C for temp, %RH for rh, lux for lux */
    uint8_t valid;        /* 0 = missing/invalid (breaks line) */
    uint8_t cusum_alarm;  /* non-zero marks a detected step/drift point */
} OwlOledPoint;

typedef struct {
    const OwlOledPoint *points;
    size_t count;
    uint32_t max_gap_s;   /* time step > max_gap_s breaks line; 0 defaults to 6s */
} OwlOledSeries;

/*
 * Indicative Kalman forecast overlay rendered to the right of the `now` line.
 * Note: the ±1-sigma funnel is linearly interpolated from `now` (0) to
 * `horizon_s` (`sigma_centi_c`), not per-step covariance propagation.
 */
typedef struct {
    uint8_t valid;        /* 0 = no forecast (forecast zone stays blank) */
    uint32_t horizon_s;   /* forecast horizon shown in bottom bar, e.g. 60s */
    int32_t est_centi_c;  /* current Kalman filtered estimate at now */
    int32_t pred_centi_c; /* forecast value at now + horizon_s */
    int32_t sigma_centi_c;/* 1-sigma uncertainty in [0, OWL_OLED_SIGMA_MAX_CENTI_C] */
    int8_t trend;         /* >0 rising ('^'), <0 falling ('v'), 0 flat ('=') */
    uint8_t cusum_active; /* non-zero when CUSUM change detector is active */
} OwlOledKalmanOverlay;

typedef struct {
    const char *policy_name; /* e.g. "ADS2", "EDF", "FP" */
    uint8_t hi_mode;         /* 0 = LC mode, non-zero = HI mode */
    uint16_t busy_util_pm;   /* 0..1000+ per-mille busy ratio estimate */
    uint32_t completed_jobs;
    uint32_t miss_jobs;
    uint32_t low_suppressed_cnt;
    uint32_t dht_ok;
    uint32_t dht_err;
} OwlOledDiagInfo;

typedef struct {
    OwlOledPage page;
    uint32_t now_s;
    uint32_t window_s;
    OwlOledSeries temp_series;
    OwlOledSeries rh_series;
    OwlOledSeries lux_series;
    uint8_t temp_valid;
    int32_t temp_centi_c;
    uint8_t rh_valid;
    int32_t rh_percent;
    uint8_t lux_valid;
    uint32_t lux;
    uint8_t wifi_online;
    uint8_t uart_online;
    uint8_t scan_active;
    uint8_t scan_progress_pct;
    uint8_t need_calibration;
    uint8_t sensor_fault;
    OwlOledKalmanOverlay kalman;
    OwlOledDiagInfo diag;
} OwlOledSnapshot;

/*
 * Renders one of the 4 SSD1309 OLED pages into a 1024-byte page buffer.
 * Pure integer C11 with zero heap allocation and no libm dependency.
 * Returns -1 if frame/snap is NULL, page >= OWL_OLED_PAGE_COUNT, or any
 * series has count > 0 with points == NULL.
 * Values outside physical bounds are treated as invalid (never truncated
 * into bogus values and never triggering signed overflow).
 */
int OwlRenderOledPage(uint8_t frame[OWL_OLED_BYTES], const OwlOledSnapshot *snap);

#ifdef __cplusplus
}
#endif

#endif /* OWL_OLED_PAGES_H */

#ifndef OWL_THERMAL_FIELD_H
#define OWL_THERMAL_FIELD_H

#include <stdint.h>
#include <stddef.h>

/* Strictly matches esp32/tft_isotherm_demo/field_grid.h (31x21, 651 points, LSB mask). */
#define OWL_TF_COLS       31u
#define OWL_TF_ROWS       21u
#define OWL_TF_POINTS     (OWL_TF_COLS * OWL_TF_ROWS)
#define OWL_TF_MASK_BYTES ((OWL_TF_POINTS + 7u) / 8u)

typedef struct {
    double x_min_mm;
    double x_max_mm;
    double y_near_mm;
    double y_far_mm;
    double tau_s;
    double v0_c2;
    double a0_mm2;
    double eps_mm;
    double support_radius_mm;
    double min_weight_sum;
    double max_age_s;
    uint8_t min_neighbors;
    uint8_t max_neighbors;
} OwlFieldConfig;

/* Surface temperature sample (kept separate from ambient air temperature). */
typedef struct {
    double x_mm;
    double y_mm;
    double surface_temp_c;
    double variance_c2;
    double area_mm2;
    uint32_t ts_ms;
    uint8_t valid;
} OwlFieldSample;

typedef struct {
    int16_t centi_c[OWL_TF_ROWS][OWL_TF_COLS];
    uint8_t valid[OWL_TF_MASK_BYTES];
    uint32_t first_ms;
    uint32_t last_ms;
    uint16_t covered_count;
    uint16_t valid_sample_count;
} OwlThermalGrid;

typedef enum {
    OWL_DEW_SAFE  = 0,
    OWL_DEW_WATCH = 1,
    OWL_DEW_RISK  = 2,
} OwlDewLevel;

/* Low-confidence reason bit flags for condensation risk output. */
#define OWL_DEW_FLAG_STALE_ENV    (1u << 0)
#define OWL_DEW_FLAG_REFLECTIVE   (1u << 1)
#define OWL_DEW_FLAG_SINGLE_RH    (1u << 2)

typedef struct {
    double dew_point_c;
    double margin_c;
    OwlDewLevel level;
    uint32_t env_ts_ms;
    uint32_t low_conf_flags;
} OwlDewRisk;

#ifdef __cplusplus
extern "C" {
#endif

void OwlFieldConfigDefault(OwlFieldConfig *cfg);

/*
 * Reconstructs a 31x21 surface temperature grid using quality-weighted regularized IDW.
 * Unknown cells keep valid bit = 0. Legitimate 0.0 C and negative temperatures are preserved.
 * Returns 0 on success, -1 on invalid config/arguments.
 */
int OwlFieldReconstruct(const OwlFieldConfig *cfg,
                        const OwlFieldSample *samples,
                        size_t count,
                        uint32_t now_ms,
                        OwlThermalGrid *out_grid);

/* Helper to read/write coverage bit using LSB-first (i % 8) ordering. */
int OwlFieldGridIsCovered(const OwlThermalGrid *grid, uint32_t col, uint32_t row);

/*
 * Computes dew point using Magnus approximation (constants 17.62 / 243.12).
 * Valid for air_temp_c in [-40, 60] and 0 < rh_pct <= 100.
 */
int OwlDewPointCalc(double air_temp_c, double rh_pct, double *out_dew_c);

/*
 * Evaluates surface condensation risk against ambient air temperature & humidity.
 * Returns 0 on success, -1 on invalid inputs.
 */
int OwlCondensationAssess(double surface_temp_c,
                          double air_temp_c,
                          double rh_pct,
                          double watch_band_c,
                          uint32_t env_ts_ms,
                          uint32_t now_ms,
                          uint32_t max_env_age_ms,
                          uint32_t low_conf_flags,
                          OwlDewRisk *out_risk);

#ifdef __cplusplus
}
#endif

#endif

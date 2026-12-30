#ifndef OWL_SQUARE_SMOOTH_H
#define OWL_SQUARE_SMOOTH_H

#include <stdint.h>

#include "gimbal_controller.h"
#include "ground_scan.h"

typedef enum {
    OWL_SQ_IDLE = 0,
    OWL_SQ_APPROACH = 1,
    OWL_SQ_EDGE = 2,
    OWL_SQ_DWELL = 3,
    OWL_SQ_RETURN_CENTER = 4,
    OWL_SQ_DONE = 5,
} OwlSquarePhase;

typedef struct {
    uint32_t approach_ms;   /* Smooth S-curve to BL corner, default 1200 ms */
    uint32_t edge_ms;       /* Fallback per-edge duration if target_deg_s <= 0 */
    uint32_t dwell_ms;      /* Locked corner hold, default 250 ms */
    uint32_t return_ms;     /* Smooth S-curve back to center, default 800 ms */
    float target_deg_s;     /* Target max-axis angular speed for constant-speed edges (default 95 deg/s) */
    float lpf_alpha;        /* EMA filter alpha in (0, 1], default 1.0 (bypass lag) */
    uint16_t deadband_us;   /* Output hysteresis deadband in us, default 0 during motion */
} OwlSquareConfig;

typedef struct {
    OwlSquareConfig cfg;
    OwlGroundGeom geom;
    OwlGimbalCalibration cal;

    OwlSquarePhase phase;
    uint8_t total_laps;
    uint8_t cur_lap;        /* 0-based current lap */
    uint8_t cur_edge;       /* 0: BL->BR, 1: BR->TR, 2: TR->TL, 3: TL->BL */
    uint32_t phase_start_ms;

    int32_t corners_x[4];
    int32_t corners_y[4];
    int32_t corner_pan_cdeg[4];
    int32_t corner_tilt_cdeg[4];
    uint8_t use_custom_angles;
    uint8_t use_homography;
    OwlHomography hom;
    double start_u;
    double start_v;
    uint32_t edge_dur_ms[4]; /* Dynamic constant-angular-speed duration per edge */
    int32_t center_x;
    int32_t center_y;
    int32_t center_pan_cdeg;
    int32_t center_tilt_cdeg;

    int32_t start_x_mm;
    int32_t start_y_mm;
    int32_t start_pan_cdeg;
    int32_t start_tilt_cdeg;
    int32_t cur_x_mm;
    int32_t cur_y_mm;
    int32_t cur_pan_cdeg;
    int32_t cur_tilt_cdeg;

    float filt_pan_us;
    float filt_tilt_us;
    uint16_t out_pan_us;
    uint16_t out_tilt_us;
    uint8_t output_changed;
} OwlSquareDemo;

#ifdef __cplusplus
extern "C" {
#endif

void OwlSquareConfigDefault(OwlSquareConfig *cfg);

/*
 * Validates all 4 square corners and the center against cal limits.
 * Returns 0 on success, -1 if any argument is invalid or any corner is OOB.
 */
int OwlSquareStart(OwlSquareDemo *sq,
                   const OwlGroundGeom *geom,
                   const OwlGimbalCalibration *cal,
                   const OwlSquareConfig *cfg,
                   uint8_t laps,
                   uint16_t init_pan_us,
                   uint16_t init_tilt_us,
                   uint32_t now_ms);

/*
 * Validates 4 calibrated corner angles (ordered clockwise TL->TR->BR->BL or any closed quad)
 * directly against cal limits, bypassing ground-plane projection errors.
 */
int OwlSquareStartCorners(OwlSquareDemo *sq,
                          const OwlGroundGeom *geom,
                          const OwlGimbalCalibration *cal,
                          const OwlSquareConfig *cfg,
                          uint8_t laps,
                          const int32_t pan_cdeg[4],
                          const int32_t tilt_cdeg[4],
                          uint16_t init_pan_us,
                          uint16_t init_tilt_us,
                          uint32_t now_ms);

/*
 * Traces the calibrated ground square in projective (u, v) space using a 3x3
 * ray-plane homography (clockwise TL(0,1)->TR(1,1)->BR(1,0)->BL(0,0)), yielding
 * mathematically straight lines on the floor without angle-interpolation bulging.
 */
int OwlSquareStartHomography(OwlSquareDemo *sq,
                             const OwlGroundGeom *geom,
                             const OwlGimbalCalibration *cal,
                             const OwlSquareConfig *cfg,
                             uint8_t laps,
                             const OwlHomography *hom,
                             uint16_t init_pan_us,
                             uint16_t init_tilt_us,
                             uint32_t now_ms);

void OwlSquareStop(OwlSquareDemo *sq);

/*
 * Advances the anti-jitter S-curve trajectory and updates filtered PWM output.
 * Returns 1 when a tick updated state, 0 if idle/done.
 */
int OwlSquareTick(OwlSquareDemo *sq, uint32_t now_ms);

#ifdef __cplusplus
}
#endif

#endif

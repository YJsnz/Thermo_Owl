#ifndef OWL_GROUND_SCAN_H
#define OWL_GROUND_SCAN_H

#include <stdint.h>

#include "gimbal_controller.h"

#define OWL_SCAN_MIN_DIM 2u
#define OWL_SCAN_MAX_DIM 12u
#define OWL_SCAN_MAX_POINTS (OWL_SCAN_MAX_DIM * OWL_SCAN_MAX_DIM)

typedef enum {
    OWL_SCAN_PT_PENDING = 0,
    OWL_SCAN_PT_MOVING = 1,
    OWL_SCAN_PT_DONE = 2,
    OWL_SCAN_PT_OOB = 3,
} OwlScanPointStatus;

typedef struct {
    int32_t height_mm;      /* Gimbal optical height above floor, default 750 mm */
    int32_t y_near_mm;      /* Near edge in front of gimbal, default 300 mm */
    int32_t y_far_mm;       /* Far edge in front of gimbal, default 1300 mm */
    int32_t x_half_mm;      /* Half-width left/right, default 500 mm (1m total) */
    int32_t tilt_ref_cdeg;  /* Downward pitch corresponding to servo tilt=0 deg, default 4500 (45 deg) */
    uint8_t rows;           /* Default 6 */
    uint8_t cols;           /* Default 6 */
    uint32_t dwell_ms;      /* Pause at each settled point for laser observation, default 350 ms */
} OwlGroundGeom;

typedef struct {
    uint8_t row;
    uint8_t col;
    int32_t x_mm;
    int32_t y_mm;
    int32_t pan_cdeg;
    int32_t tilt_cdeg;
    OwlScanPointStatus status;
} OwlScanPoint;

typedef struct {
    OwlGroundGeom geom;
    uint8_t corners_only;
    uint16_t count;
    uint16_t reachable_count;
    uint16_t oob_count;
    OwlScanPoint points[OWL_SCAN_MAX_POINTS];
} OwlGroundScan;

#ifdef __cplusplus
extern "C" {
#endif

void OwlGroundGeomDefault(OwlGroundGeom *geom);
/* Returns 0 on success, -1 on invalid geometry (height <= 0 or y <= 0). */
int OwlGroundPointToAngles(const OwlGroundGeom *geom,
                           int32_t x_mm, int32_t y_mm,
                           int32_t *out_pan_cdeg, int32_t *out_tilt_cdeg);
/*
 * Builds either a serpentine rows x cols grid (corners_only == 0) or a 5-point
 * boundary alignment sequence (near-left, near-right, far-right, far-left, center).
 * Returns 0 on success, -1 on invalid geometry or arguments.
 */
int OwlGroundScanBuild(OwlGroundScan *scan,
                       const OwlGroundGeom *geom,
                       const OwlGimbalCalibration *cal,
                       int corners_only);

/*
 * Builds either a serpentine rows x cols grid or a 5-point alignment sequence
 * directly from 4 calibrated clockwise corner angles (0:TL, 1:TR, 2:BR, 3:BL).
 */
int OwlGroundScanBuildFromCorners(OwlGroundScan *scan,
                                  const OwlGroundGeom *geom,
                                  const OwlGimbalCalibration *cal,
                                  const int32_t pan_cdeg[4],
                                  const int32_t tilt_cdeg[4],
                                  int corners_only);

typedef struct {
    uint8_t valid;
    double tref_deg;
    double h[8]; /* h00, h01, h02, h10, h11, h12, h20, h21 (h22 = 1.0) */
} OwlHomography;

/*
 * Evaluates a 3x3 ray-plane homography at unit-square coordinates (u, v) in [0, 1]^2:
 *   (0, 0)=BL, (1, 0)=BR, (1, 1)=TR, (0, 1)=TL
 * Maps [u, v, 1]^T -> ray tangent [tan(pan), tan(tilt - tref)/cos(pan), 1]^T.
 */
int OwlHomographyEval(const OwlHomography *hom, double u, double v,
                      int32_t *out_pan_cdeg, int32_t *out_tilt_cdeg);

/*
 * Builds either a serpentine rows x cols grid or a 5-point alignment sequence
 * using a calibrated 3x3 ray-plane homography (projectively accurate on flat floor).
 */
int OwlGroundScanBuildFromHomography(OwlGroundScan *scan,
                                     const OwlGroundGeom *geom,
                                     const OwlGimbalCalibration *cal,
                                     const OwlHomography *hom,
                                     int corners_only);

#ifdef __cplusplus
}
#endif

#endif

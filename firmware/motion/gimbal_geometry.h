#ifndef OWL_GIMBAL_GEOMETRY_H
#define OWL_GIMBAL_GEOMETRY_H

#include <stdint.h>

#define OWL_MOTION_ABS_ANGLE_MAX_CDEG 36000
#define OWL_MOTION_MAX_PERIOD_MS      1000u

typedef enum {
    OWL_MOTION_OK = 0,
    OWL_MOTION_ERR_INVALID_ARG = -1,
    OWL_MOTION_ERR_UNCALIBRATED = -2,
    OWL_MOTION_ERR_OUT_OF_LIMITS = -3,
    OWL_MOTION_ERR_SINGULAR = -4,
    OWL_MOTION_ERR_OCCLUDED = -5,
    OWL_MOTION_ERR_OVERFLOW = -6,
} OwlMotionStatus;

typedef enum {
    OWL_MOTION_MODEL_ANALYTICAL = 0,
    OWL_MOTION_MODEL_HOMOGRAPHY = 1,
} OwlMotionModelKind;

typedef struct {
    uint32_t cal_id;
    uint8_t clearance_verified;
    OwlMotionModelKind model;

    /* Analytical gimbal center & height (mm) */
    double xc_mm;
    double yc_mm;
    double height_mm;

    /* Zero offsets & soft limits (centi-degrees) */
    int32_t pan_zero_cdeg;
    int32_t tilt_zero_cdeg;
    int32_t pan_min_cdeg;
    int32_t pan_max_cdeg;
    int32_t tilt_min_cdeg;
    int32_t tilt_max_cdeg;

    /* Row-major 3x3 homography: ground (x_mm, y_mm, 1) -> ray (rx, ry, rz) */
    double homography[9];

    /* Optional ground ROI filter (mm) */
    uint8_t has_roi;
    double roi_x_min_mm;
    double roi_x_max_mm;
    double roi_y_min_mm;
    double roi_y_max_mm;

    /* Trajectory timing bounds */
    uint32_t max_speed_cdeg_s;
    uint32_t max_accel_cdeg_s2;
    uint32_t update_period_ms;
} OwlMotionCalibration;

typedef struct {
    double x_mm;
    double y_mm;
    int32_t pan_cdeg;
    int32_t tilt_cdeg;
    uint8_t reachable;
} OwlMotionTarget;

#ifdef __cplusplus
extern "C" {
#endif

OwlMotionStatus OwlMotionValidateCalibration(const OwlMotionCalibration *cal);

/*
 * Inverse kinematics: ground (x_mm, y_mm) -> (pan_cdeg, tilt_cdeg).
 * Never clamps unreachable angles into soft limits; returns ERR_OUT_OF_LIMITS
 * with out->reachable = 0 when outside ROI or angle limits.
 * Note: reachable == 1 only reflects pure mathematical / axis-aligned ROI / soft-limit
 * checks; it does NOT replace ESP32 local calibration, limits, or obstacle clearance.
 */
OwlMotionStatus OwlMotionGroundToAngles(const OwlMotionCalibration *cal,
                                        double x_mm,
                                        double y_mm,
                                        int32_t last_pan_cdeg,
                                        OwlMotionTarget *out);

/* Forward kinematics: (pan_cdeg, tilt_cdeg) -> ground (x_mm, y_mm). */
OwlMotionStatus OwlMotionAnglesToGround(const OwlMotionCalibration *cal,
                                        int32_t pan_cdeg,
                                        int32_t tilt_cdeg,
                                        double *out_x_mm,
                                        double *out_y_mm);

/* Projects photo pixel (u_px, v_px) through row-major 3x3 H_photo to ground (mm). */
OwlMotionStatus OwlMotionPhotoToGround(const double H_photo[9],
                                       double u_px,
                                       double v_px,
                                       double *out_x_mm,
                                       double *out_y_mm);

/*
 * Synchronized cubic trajectory duration lower bound:
 * T >= max_axis(max(1.5*|dtheta|/v_max, sqrt(6*|dtheta|/a_max)))
 * rounded up to update_period_ms.
 */
OwlMotionStatus OwlMotionEstimateMoveMs(const OwlMotionCalibration *cal,
                                        int32_t pan0_cdeg,
                                        int32_t tilt0_cdeg,
                                        int32_t pan1_cdeg,
                                        int32_t tilt1_cdeg,
                                        uint32_t *out_ms);

#ifdef __cplusplus
}
#endif

#endif

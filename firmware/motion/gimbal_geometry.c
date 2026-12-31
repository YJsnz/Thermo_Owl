#include "gimbal_geometry.h"
#include <math.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define OWL_MOTION_DET_EPS   1e-12
#define OWL_MOTION_HOMOG_EPS 1e-9
#define OWL_MOTION_RAY_EPS   1e-6
#define OWL_MOTION_R_EPS_MM  1e-6

static double deg_to_rad(double deg)
{
    return deg * (M_PI / 180.0);
}

static double rad_to_deg(double rad)
{
    return rad * (180.0 / M_PI);
}

static double det3x3(const double m[9])
{
    return m[0] * (m[4] * m[8] - m[5] * m[7])
         - m[1] * (m[3] * m[8] - m[5] * m[6])
         + m[2] * (m[3] * m[7] - m[4] * m[6]);
}

static int invert3x3(const double m[9], double inv[9])
{
    double det = det3x3(m);
    if (!isfinite(det) || fabs(det) <= OWL_MOTION_DET_EPS) {
        return -1;
    }
    double inv_det = 1.0 / det;
    inv[0] = (m[4] * m[8] - m[5] * m[7]) * inv_det;
    inv[1] = (m[2] * m[7] - m[1] * m[8]) * inv_det;
    inv[2] = (m[1] * m[5] - m[2] * m[4]) * inv_det;
    inv[3] = (m[5] * m[6] - m[3] * m[8]) * inv_det;
    inv[4] = (m[0] * m[8] - m[2] * m[6]) * inv_det;
    inv[5] = (m[2] * m[3] - m[0] * m[5]) * inv_det;
    inv[6] = (m[3] * m[7] - m[4] * m[6]) * inv_det;
    inv[7] = (m[1] * m[6] - m[0] * m[7]) * inv_det;
    inv[8] = (m[0] * m[4] - m[1] * m[3]) * inv_det;
    return 0;
}

static OwlMotionStatus validate_matrix3x3(const double m[9])
{
    for (int i = 0; i < 9; ++i) {
        if (!isfinite(m[i])) {
            return OWL_MOTION_ERR_INVALID_ARG;
        }
    }
    double det = det3x3(m);
    if (!isfinite(det) || fabs(det) <= OWL_MOTION_DET_EPS) {
        return OWL_MOTION_ERR_SINGULAR;
    }
    return OWL_MOTION_OK;
}

static int angle_in_range(int32_t cdeg)
{
    return cdeg >= -OWL_MOTION_ABS_ANGLE_MAX_CDEG && cdeg <= OWL_MOTION_ABS_ANGLE_MAX_CDEG;
}

OwlMotionStatus OwlMotionValidateCalibration(const OwlMotionCalibration *cal)
{
    if (!cal) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    if (cal->cal_id == 0u || !cal->clearance_verified) {
        return OWL_MOTION_ERR_UNCALIBRATED;
    }
    if (!angle_in_range(cal->pan_zero_cdeg) || !angle_in_range(cal->tilt_zero_cdeg) ||
        !angle_in_range(cal->pan_min_cdeg) || !angle_in_range(cal->pan_max_cdeg) ||
        !angle_in_range(cal->tilt_min_cdeg) || !angle_in_range(cal->tilt_max_cdeg)) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    if (cal->update_period_ms > OWL_MOTION_MAX_PERIOD_MS) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    if (cal->pan_min_cdeg >= cal->pan_max_cdeg ||
        cal->tilt_min_cdeg >= cal->tilt_max_cdeg) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    if (cal->has_roi) {
        if (!isfinite(cal->roi_x_min_mm) || !isfinite(cal->roi_x_max_mm) ||
            !isfinite(cal->roi_y_min_mm) || !isfinite(cal->roi_y_max_mm) ||
            cal->roi_x_min_mm >= cal->roi_x_max_mm ||
            cal->roi_y_min_mm >= cal->roi_y_max_mm) {
            return OWL_MOTION_ERR_INVALID_ARG;
        }
    }
    if (cal->model == OWL_MOTION_MODEL_ANALYTICAL) {
        if (!isfinite(cal->xc_mm) || !isfinite(cal->yc_mm) ||
            !isfinite(cal->height_mm) || cal->height_mm <= 0.0) {
            return OWL_MOTION_ERR_INVALID_ARG;
        }
    } else if (cal->model == OWL_MOTION_MODEL_HOMOGRAPHY) {
        OwlMotionStatus mst = validate_matrix3x3(cal->homography);
        if (mst != OWL_MOTION_OK) {
            return mst;
        }
    } else {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    return OWL_MOTION_OK;
}

OwlMotionStatus OwlMotionGroundToAngles(const OwlMotionCalibration *cal,
                                        double x_mm,
                                        double y_mm,
                                        int32_t last_pan_cdeg,
                                        OwlMotionTarget *out)
{
    if (!out) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    out->x_mm = x_mm;
    out->y_mm = y_mm;
    out->pan_cdeg = 0;
    out->tilt_cdeg = 0;
    out->reachable = 0u;

    OwlMotionStatus st = OwlMotionValidateCalibration(cal);
    if (st != OWL_MOTION_OK) {
        return st;
    }
    if (!isfinite(x_mm) || !isfinite(y_mm) || !angle_in_range(last_pan_cdeg)) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    if (cal->has_roi) {
        if (x_mm < cal->roi_x_min_mm || x_mm > cal->roi_x_max_mm ||
            y_mm < cal->roi_y_min_mm || y_mm > cal->roi_y_max_mm) {
            return OWL_MOTION_ERR_OUT_OF_LIMITS;
        }
    }

    int64_t pan64 = 0;
    int64_t tilt64 = 0;

    if (cal->model == OWL_MOTION_MODEL_ANALYTICAL) {
        double dx = x_mm - cal->xc_mm;
        double dy = y_mm - cal->yc_mm;
        double r = hypot(dx, dy);
        if (r < OWL_MOTION_R_EPS_MM) {
            pan64 = (int64_t)last_pan_cdeg;
            tilt64 = (int64_t)cal->tilt_zero_cdeg + 9000;
        } else {
            double yaw_deg = rad_to_deg(atan2(dy, dx));
            double pitch_deg = rad_to_deg(atan2(cal->height_mm, r));
            pan64 = (int64_t)cal->pan_zero_cdeg + (int64_t)llround(yaw_deg * 100.0);
            tilt64 = (int64_t)cal->tilt_zero_cdeg + (int64_t)llround(pitch_deg * 100.0);
        }
    } else {
        const double *H = cal->homography;
        double rx = H[0] * x_mm + H[1] * y_mm + H[2];
        double ry = H[3] * x_mm + H[4] * y_mm + H[5];
        double rz = H[6] * x_mm + H[7] * y_mm + H[8];
        if (!isfinite(rx) || !isfinite(ry) || !isfinite(rz) || rz <= OWL_MOTION_RAY_EPS) {
            return OWL_MOTION_ERR_SINGULAR;
        }
        double pan_deg = rad_to_deg(atan2(rx, rz));
        double tilt_deg = rad_to_deg(atan2(ry, hypot(rx, rz)));
        pan64 = (int64_t)cal->pan_zero_cdeg + (int64_t)llround(pan_deg * 100.0);
        tilt64 = (int64_t)cal->tilt_zero_cdeg + (int64_t)llround(tilt_deg * 100.0);
    }

    if (pan64 < -OWL_MOTION_ABS_ANGLE_MAX_CDEG || pan64 > OWL_MOTION_ABS_ANGLE_MAX_CDEG ||
        tilt64 < -OWL_MOTION_ABS_ANGLE_MAX_CDEG || tilt64 > OWL_MOTION_ABS_ANGLE_MAX_CDEG) {
        return OWL_MOTION_ERR_OVERFLOW;
    }

    int32_t pan_cdeg = (int32_t)pan64;
    int32_t tilt_cdeg = (int32_t)tilt64;
    out->pan_cdeg = pan_cdeg;
    out->tilt_cdeg = tilt_cdeg;

    if (pan_cdeg < cal->pan_min_cdeg || pan_cdeg > cal->pan_max_cdeg ||
        tilt_cdeg < cal->tilt_min_cdeg || tilt_cdeg > cal->tilt_max_cdeg) {
        out->reachable = 0u;
        return OWL_MOTION_ERR_OUT_OF_LIMITS;
    }

    out->reachable = 1u;
    return OWL_MOTION_OK;
}

OwlMotionStatus OwlMotionAnglesToGround(const OwlMotionCalibration *cal,
                                        int32_t pan_cdeg,
                                        int32_t tilt_cdeg,
                                        double *out_x_mm,
                                        double *out_y_mm)
{
    if (!out_x_mm || !out_y_mm) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    OwlMotionStatus st = OwlMotionValidateCalibration(cal);
    if (st != OWL_MOTION_OK) {
        return st;
    }

    if (!angle_in_range(pan_cdeg) || !angle_in_range(tilt_cdeg)) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }

    double pan_rad = deg_to_rad((double)((int64_t)pan_cdeg - (int64_t)cal->pan_zero_cdeg) / 100.0);
    double tilt_rad = deg_to_rad((double)((int64_t)tilt_cdeg - (int64_t)cal->tilt_zero_cdeg) / 100.0);

    if (cal->model == OWL_MOTION_MODEL_ANALYTICAL) {
        if (tilt_rad <= OWL_MOTION_RAY_EPS || tilt_rad > (M_PI * 0.5 + 1e-4)) {
            return OWL_MOTION_ERR_SINGULAR;
        }
        double t = tan(tilt_rad);
        if (!isfinite(t) || t <= OWL_MOTION_RAY_EPS) {
            return OWL_MOTION_ERR_SINGULAR;
        }
        double r = cal->height_mm / t;
        *out_x_mm = cal->xc_mm + r * cos(pan_rad);
        *out_y_mm = cal->yc_mm + r * sin(pan_rad);
        return OWL_MOTION_OK;
    }

    double inv[9];
    if (invert3x3(cal->homography, inv) != 0) {
        return OWL_MOTION_ERR_SINGULAR;
    }
    double cp = cos(pan_rad);
    double sp = sin(pan_rad);
    double ct = cos(tilt_rad);
    double stilt = sin(tilt_rad);
    double rx = ct * sp;
    double ry = stilt;
    double rz = ct * cp;

    double gx = inv[0] * rx + inv[1] * ry + inv[2] * rz;
    double gy = inv[3] * rx + inv[4] * ry + inv[5] * rz;
    double gw = inv[6] * rx + inv[7] * ry + inv[8] * rz;
    if (!isfinite(gx) || !isfinite(gy) || !isfinite(gw) || fabs(gw) <= OWL_MOTION_HOMOG_EPS) {
        return OWL_MOTION_ERR_SINGULAR;
    }
    *out_x_mm = gx / gw;
    *out_y_mm = gy / gw;
    return OWL_MOTION_OK;
}

OwlMotionStatus OwlMotionPhotoToGround(const double H_photo[9],
                                       double u_px,
                                       double v_px,
                                       double *out_x_mm,
                                       double *out_y_mm)
{
    if (!H_photo || !out_x_mm || !out_y_mm || !isfinite(u_px) || !isfinite(v_px)) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    OwlMotionStatus mst = validate_matrix3x3(H_photo);
    if (mst != OWL_MOTION_OK) {
        return mst;
    }
    double a = H_photo[0] * u_px + H_photo[1] * v_px + H_photo[2];
    double b = H_photo[3] * u_px + H_photo[4] * v_px + H_photo[5];
    double c = H_photo[6] * u_px + H_photo[7] * v_px + H_photo[8];
    if (!isfinite(a) || !isfinite(b) || !isfinite(c) || fabs(c) <= OWL_MOTION_HOMOG_EPS) {
        return OWL_MOTION_ERR_SINGULAR;
    }
    *out_x_mm = a / c;
    *out_y_mm = b / c;
    return OWL_MOTION_OK;
}

static double axis_min_time_s(int64_t d_cdeg, uint32_t v_max_cdeg_s, uint32_t a_max_cdeg_s2)
{
    double dist = fabs((double)d_cdeg);
    if (dist == 0.0) {
        return 0.0;
    }
    double t_v = 1.5 * dist / (double)v_max_cdeg_s;
    double t_a = sqrt(6.0 * dist / (double)a_max_cdeg_s2);
    return (t_v > t_a) ? t_v : t_a;
}

OwlMotionStatus OwlMotionEstimateMoveMs(const OwlMotionCalibration *cal,
                                        int32_t pan0_cdeg,
                                        int32_t tilt0_cdeg,
                                        int32_t pan1_cdeg,
                                        int32_t tilt1_cdeg,
                                        uint32_t *out_ms)
{
    if (!cal || !out_ms || cal->max_speed_cdeg_s == 0u || cal->max_accel_cdeg_s2 == 0u ||
        cal->update_period_ms > OWL_MOTION_MAX_PERIOD_MS ||
        !angle_in_range(pan0_cdeg) || !angle_in_range(tilt0_cdeg) ||
        !angle_in_range(pan1_cdeg) || !angle_in_range(tilt1_cdeg)) {
        return OWL_MOTION_ERR_INVALID_ARG;
    }
    double t_pan = axis_min_time_s((int64_t)pan1_cdeg - (int64_t)pan0_cdeg,
                                   cal->max_speed_cdeg_s, cal->max_accel_cdeg_s2);
    double t_tilt = axis_min_time_s((int64_t)tilt1_cdeg - (int64_t)tilt0_cdeg,
                                    cal->max_speed_cdeg_s, cal->max_accel_cdeg_s2);
    double t_s = (t_pan > t_tilt) ? t_pan : t_tilt;
    if (t_s == 0.0) {
        *out_ms = 0u;
        return OWL_MOTION_OK;
    }
    double raw_ms_d = ceil(t_s * 1000.0);
    if (!isfinite(raw_ms_d) || raw_ms_d < 0.0 || raw_ms_d > (double)UINT32_MAX) {
        return OWL_MOTION_ERR_OVERFLOW;
    }
    uint32_t raw_ms = (uint32_t)raw_ms_d;
    uint32_t period = cal->update_period_ms;
    if (period > 1u) {
        uint32_t rem = raw_ms % period;
        if (rem != 0u) {
            uint32_t pad = period - rem;
            if (UINT32_MAX - raw_ms < pad) {
                return OWL_MOTION_ERR_OVERFLOW;
            }
            raw_ms += pad;
        }
    }
    *out_ms = raw_ms;
    return OWL_MOTION_OK;
}

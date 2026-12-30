#include <assert.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include "gimbal_geometry.h"

static OwlMotionCalibration make_analytical_cal(void)
{
    OwlMotionCalibration cal = { 0 };
    cal.cal_id = 1u;
    cal.clearance_verified = 1u;
    cal.model = OWL_MOTION_MODEL_ANALYTICAL;
    cal.xc_mm = 0.0;
    cal.yc_mm = 0.0;
    cal.height_mm = 750.0;
    cal.pan_min_cdeg = -18000;
    cal.pan_max_cdeg = 18000;
    cal.tilt_min_cdeg = 0;
    cal.tilt_max_cdeg = 9000;
    cal.has_roi = 1u;
    cal.roi_x_min_mm = -500.0;
    cal.roi_x_max_mm = 500.0;
    cal.roi_y_min_mm = 300.0;
    cal.roi_y_max_mm = 1300.0;
    cal.max_speed_cdeg_s = 6000u;   /* 60 deg/s */
    cal.max_accel_cdeg_s2 = 12000u; /* 120 deg/s^2 */
    cal.update_period_ms = 20u;
    return cal;
}

static void test_validation(void)
{
    assert(OwlMotionValidateCalibration(NULL) == OWL_MOTION_ERR_INVALID_ARG);
    OwlMotionCalibration cal = make_analytical_cal();
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_OK);

    cal.cal_id = 0u;
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_UNCALIBRATED);
    cal.cal_id = 1u;
    cal.clearance_verified = 0u;
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_UNCALIBRATED);
    cal.clearance_verified = 1u;
    cal.height_mm = NAN;
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_INVALID_ARG);
    cal.height_mm = 750.0;
    cal.pan_min_cdeg = 1000;
    cal.pan_max_cdeg = 1000;
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_INVALID_ARG);

    /* Singular homography rejected. */
    cal.pan_min_cdeg = -9000;
    cal.pan_max_cdeg = 9000;
    cal.model = OWL_MOTION_MODEL_HOMOGRAPHY;
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_SINGULAR);

    /* Huge identical rows cause det3x3 to overflow into Inf - Inf = NaN. */
    cal.model = OWL_MOTION_MODEL_HOMOGRAPHY;
    for (int i = 0; i < 9; ++i) {
        cal.homography[i] = 1e200;
    }
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_SINGULAR);
    OwlMotionTarget target;
    assert(OwlMotionGroundToAngles(&cal, 100.0, 200.0, 0, &target) == OWL_MOTION_ERR_SINGULAR);
    assert(target.reachable == 0u);

    /* Extreme INT32_MAX / INT32_MIN zero offsets and limits rejected. */
    cal = make_analytical_cal();
    cal.pan_zero_cdeg = INT32_MAX;
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_INVALID_ARG);
    cal.pan_zero_cdeg = INT32_MIN;
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_INVALID_ARG);
    cal = make_analytical_cal();
    cal.update_period_ms = OWL_MOTION_MAX_PERIOD_MS + 1u;
    assert(OwlMotionValidateCalibration(&cal) == OWL_MOTION_ERR_INVALID_ARG);
}

static void test_analytical_roundtrip_and_singularity(void)
{
    OwlMotionCalibration cal = make_analytical_cal();
    OwlMotionTarget target;
    const double xs[3] = { -400.0, 0.0, 400.0 };
    const double ys[3] = { 400.0, 800.0, 1200.0 };

    for (int i = 0; i < 3; ++i) {
        for (int j = 0; j < 3; ++j) {
            assert(OwlMotionGroundToAngles(&cal, xs[i], ys[j], 0, &target) == OWL_MOTION_OK);
            assert(target.reachable == 1u);
            double gx = 0.0, gy = 0.0;
            assert(OwlMotionAnglesToGround(&cal, target.pan_cdeg, target.tilt_cdeg, &gx, &gy) ==
                   OWL_MOTION_OK);
            assert(fabs(gx - xs[i]) < 0.5);
            assert(fabs(gy - ys[j]) < 0.5);
        }
    }

    /* r == 0 preserves last_pan_cdeg. */
    cal.has_roi = 0u;
    assert(OwlMotionGroundToAngles(&cal, 0.0, 0.0, 1234, &target) == OWL_MOTION_OK);
    assert(target.pan_cdeg == 1234);
    assert(target.tilt_cdeg == 9000);

    /* Out of ROI and out of soft limits are never clamped. */
    cal.has_roi = 1u;
    assert(OwlMotionGroundToAngles(&cal, 900.0, 500.0, 0, &target) ==
           OWL_MOTION_ERR_OUT_OF_LIMITS);
    assert(target.reachable == 0u);
    cal.has_roi = 0u;
    cal.pan_max_cdeg = 4500;
    assert(OwlMotionGroundToAngles(&cal, -100.0, 500.0, 0, &target) ==
           OWL_MOTION_ERR_OUT_OF_LIMITS);
    assert(target.reachable == 0u);
}

static void test_homography_and_photo(void)
{
    OwlMotionCalibration cal = make_analytical_cal();
    cal.model = OWL_MOTION_MODEL_HOMOGRAPHY;
    cal.has_roi = 0u;
    /* Simple invertible ray-plane matrix mapping (x, y, 1) -> (x/1000, -y/1000, 1). */
    cal.homography[0] = 0.001; cal.homography[1] = 0.0;    cal.homography[2] = 0.0;
    cal.homography[3] = 0.0;   cal.homography[4] = -0.001; cal.homography[5] = 0.0;
    cal.homography[6] = 0.0;   cal.homography[7] = 0.0;    cal.homography[8] = 1.0;
    cal.tilt_min_cdeg = -9000;
    cal.tilt_max_cdeg = 9000;

    OwlMotionTarget target;
    assert(OwlMotionGroundToAngles(&cal, 250.0, 400.0, 0, &target) == OWL_MOTION_OK);
    double gx = 0.0, gy = 0.0;
    assert(OwlMotionAnglesToGround(&cal, target.pan_cdeg, target.tilt_cdeg, &gx, &gy) ==
           OWL_MOTION_OK);
    assert(fabs(gx - 250.0) < 0.5);
    assert(fabs(gy - 400.0) < 0.5);

    double H_photo[9] = { 2.0, 0.0, 10.0, 0.0, 3.0, 20.0, 0.0, 0.0, 1.0 };
    assert(OwlMotionPhotoToGround(H_photo, 100.0, 50.0, &gx, &gy) == OWL_MOTION_OK);
    assert(fabs(gx - 210.0) < 1e-9);
    assert(fabs(gy - 170.0) < 1e-9);

    double H_bad[9] = { 1.0, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 0.0 };
    assert(OwlMotionPhotoToGround(H_bad, 10.0, 10.0, &gx, &gy) == OWL_MOTION_ERR_SINGULAR);

    /* Rank-deficient degenerate transform mapping all pixels to (10, 20). */
    double H_rank1[9] = { 0.0, 0.0, 10.0, 0.0, 0.0, 20.0, 0.0, 0.0, 1.0 };
    assert(OwlMotionPhotoToGround(H_rank1, 10.0, 20.0, &gx, &gy) == OWL_MOTION_ERR_SINGULAR);

    double H_nan[9] = { NAN, 0.0, 0.0, 0.0, 1.0, 0.0, 0.0, 0.0, 1.0 };
    assert(OwlMotionPhotoToGround(H_nan, 10.0, 20.0, &gx, &gy) == OWL_MOTION_ERR_INVALID_ARG);
    assert(OwlMotionPhotoToGround(H_photo, INFINITY, 20.0, &gx, &gy) == OWL_MOTION_ERR_INVALID_ARG);
}

static void test_move_duration(void)
{
    OwlMotionCalibration cal = make_analytical_cal();
    uint32_t ms = 0u;
    assert(OwlMotionEstimateMoveMs(&cal, 0, 0, 0, 0, &ms) == OWL_MOTION_OK);
    assert(ms == 0u);

    /* d = 30 deg = 3000 cdeg, v=6000, a=12000 -> t_v=0.75s, t_a=1.2247s -> 1225 -> rounded to 1240ms. */
    assert(OwlMotionEstimateMoveMs(&cal, 0, 0, 3000, 1000, &ms) == OWL_MOTION_OK);
    assert(ms == 1240u);
    assert(ms % cal.update_period_ms == 0u);

    /* Extreme angle inputs rejected cleanly without signed overflow. */
    assert(OwlMotionEstimateMoveMs(&cal, INT32_MIN, 0, INT32_MAX, 0, &ms) ==
           OWL_MOTION_ERR_INVALID_ARG);

    /* Valid slow speed stays within uint32_t without overflow. */
    cal.max_speed_cdeg_s = 1u;
    cal.max_accel_cdeg_s2 = 1u;
    assert(OwlMotionEstimateMoveMs(&cal, -18000, 0, 18000, 0, &ms) == OWL_MOTION_OK);
    assert(ms == 54000000u);
}

int main(void)
{
    test_validation();
    test_analytical_roundtrip_and_singularity();
    test_homography_and_photo();
    test_move_duration();
    puts("Gimbal geometry: OK");
    return 0;
}

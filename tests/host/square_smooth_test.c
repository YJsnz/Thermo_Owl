#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "square_smooth.h"

static OwlGimbalCalibration MakeCal(void)
{
    OwlGimbalCalibration cal = {0};
    cal.cal_id = 1u;
    cal.pan.min_cdeg = -7500;
    cal.pan.max_cdeg = 7000;
    cal.pan.center_us = 1350;
    cal.pan.min_us = 600;
    cal.pan.max_us = 2350;
    cal.pan.us_per_100deg = 1000;
    cal.pan.direction = -1;

    cal.tilt.min_cdeg = -6000;
    cal.tilt.max_cdeg = 9500;
    cal.tilt.center_us = 1500;
    cal.tilt.min_us = 550;
    cal.tilt.max_us = 2450;
    cal.tilt.us_per_100deg = 1000;
    cal.tilt.direction = -1;
    return cal;
}

int main(void)
{
    OwlGroundGeom geom;
    OwlGroundGeomDefault(&geom);
    geom.y_near_mm = 400;
    geom.y_far_mm = 1600;
    geom.x_half_mm = 650;
    geom.tilt_ref_cdeg = 10500;

    OwlGimbalCalibration cal = MakeCal();
    OwlSquareDemo sq;

    /* 1. Reject invalid/OOB geometry. */
    OwlGimbalCalibration tight = cal;
    tight.pan.min_cdeg = -1000;
    tight.pan.max_cdeg = 1000;
    assert(OwlSquareStart(&sq, &geom, &tight, NULL, 1, 1350, 1500, 0) != 0);
    assert(OwlSquareStart(&sq, &geom, &cal, NULL, 0, 1350, 1500, 0) != 0);

    /* 2. Full 1-lap anti-jitter simulation at 20ms (50Hz). */
    assert(OwlSquareStart(&sq, &geom, &cal, NULL, 1, 1350, 1500, 0) == 0);

    uint16_t prev_p = sq.out_pan_us;
    uint16_t prev_t = sq.out_tilt_us;
    int max_dp = 0, max_dt = 0;
    int saw_dwell = 0;
    int dwell_changes = 0;
    uint32_t now = 0;

    for (int step = 0; step < 2000 && sq.phase != OWL_SQ_DONE; ++step) {
        now += 20u;
        OwlSquarePhase prev_phase = sq.phase;
        assert(OwlSquareTick(&sq, now) == 1);
        assert(sq.out_pan_us >= cal.pan.min_us && sq.out_pan_us <= cal.pan.max_us);
        assert(sq.out_tilt_us >= cal.tilt.min_us && sq.out_tilt_us <= cal.tilt.max_us);

        int dp = abs((int)sq.out_pan_us - (int)prev_p);
        int dt = abs((int)sq.out_tilt_us - (int)prev_t);
        if (dp > max_dp) max_dp = dp;
        if (dt > max_dt) max_dt = dt;

        if (prev_phase == OWL_SQ_DWELL && sq.phase == OWL_SQ_DWELL) {
            saw_dwell = 1;
            if (sq.output_changed) dwell_changes++;
        }

        prev_p = sq.out_pan_us;
        prev_t = sq.out_tilt_us;
    }

    assert(sq.phase == OWL_SQ_DONE);
    assert(saw_dwell == 1);
    assert(dwell_changes == 0); /* Zero hunting while holding corners. */
    assert(max_dp <= 25 && max_dt <= 25); /* Bounded per-20ms step for smooth motion. */

    printf("Smooth square demo: OK (max_dp=%d us, max_dt=%d us, duration=%u ms)\n",
           max_dp, max_dt, (unsigned)now);

    /* 3. Custom clockwise 4-corner calibrated angles (TL->TR->BR->BL). */
    int32_t cp[4] = { -1800, 1800, 4200, -4200 };
    int32_t ct[4] = {  1000, 1000, -1200, -1200 };
    int32_t bad_cp[4] = { -9000, 1800, 4200, -4200 };
    assert(OwlSquareStartCorners(&sq, &geom, &cal, NULL, 1, bad_cp, ct, 1350, 1500, 0) != 0);
    assert(OwlSquareStartCorners(&sq, &geom, &cal, NULL, 1, cp, ct, 1350, 1500, 0) == 0);

    prev_p = sq.out_pan_us;
    prev_t = sq.out_tilt_us;
    max_dp = 0; max_dt = 0;
    saw_dwell = 0; dwell_changes = 0;
    now = 0;
    for (int step = 0; step < 2000 && sq.phase != OWL_SQ_DONE; ++step) {
        now += 20u;
        OwlSquarePhase prev_phase = sq.phase;
        assert(OwlSquareTick(&sq, now) == 1);
        int dp = abs((int)sq.out_pan_us - (int)prev_p);
        int dt = abs((int)sq.out_tilt_us - (int)prev_t);
        if (dp > max_dp) max_dp = dp;
        if (dt > max_dt) max_dt = dt;
        if (prev_phase == OWL_SQ_DWELL && sq.phase == OWL_SQ_DWELL) {
            saw_dwell = 1;
            if (sq.output_changed) dwell_changes++;
        }
        prev_p = sq.out_pan_us;
        prev_t = sq.out_tilt_us;
    }
    assert(sq.phase == OWL_SQ_DONE);
    assert(saw_dwell == 1 && dwell_changes == 0);
    assert(max_dp <= 25 && max_dt <= 25);
    printf("Custom 4-corner square: OK (max_dp=%d us, max_dt=%d us, duration=%u ms)\n",
           max_dp, max_dt, (unsigned)now);

    /* 4. 3x3 Ray-Plane Homography square trajectory (tref=45 deg, H=750, 1m x 1m). */
    OwlHomography hom = {0};
    hom.valid = 1u;
    hom.tref_deg = 45.0;
    hom.h[0] = 2.0; hom.h[1] = 0.0; hom.h[2] = -1.0;
    hom.h[3] = 0.0; hom.h[4] = 0.0; hom.h[5] = -1.5;
    hom.h[6] = 0.0; hom.h[7] = 2.0;
    assert(OwlSquareStartHomography(&sq, &geom, &cal, NULL, 1, &hom, 1350, 1500, 0) == 0);
    prev_p = sq.out_pan_us;
    prev_t = sq.out_tilt_us;
    max_dp = 0; max_dt = 0;
    saw_dwell = 0; dwell_changes = 0;
    now = 0;
    for (int step = 0; step < 2000 && sq.phase != OWL_SQ_DONE; ++step) {
        now += 20u;
        OwlSquarePhase prev_phase = sq.phase;
        assert(OwlSquareTick(&sq, now) == 1);
        int dp = abs((int)sq.out_pan_us - (int)prev_p);
        int dt = abs((int)sq.out_tilt_us - (int)prev_t);
        if (dp > max_dp) max_dp = dp;
        if (dt > max_dt) max_dt = dt;
        if (prev_phase == OWL_SQ_DWELL && sq.phase == OWL_SQ_DWELL) {
            saw_dwell = 1;
            if (sq.output_changed) dwell_changes++;
        }
        prev_p = sq.out_pan_us;
        prev_t = sq.out_tilt_us;
    }
    assert(sq.phase == OWL_SQ_DONE);
    assert(saw_dwell == 1 && dwell_changes == 0);
    assert(max_dp <= 25 && max_dt <= 25);
    printf("Homography square: OK (max_dp=%d us, max_dt=%d us, duration=%u ms)\n",
           max_dp, max_dt, (unsigned)now);
    return 0;
}

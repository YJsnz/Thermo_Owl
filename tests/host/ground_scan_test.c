#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

#include "ground_scan.h"

static OwlGimbalCalibration MakeWideCal(int32_t pan_lim_cdeg, int32_t tilt_lim_cdeg)
{
    OwlGimbalCalibration cal = {0};
    cal.cal_id = 1u;
    cal.pan.min_cdeg = -pan_lim_cdeg;
    cal.pan.max_cdeg = pan_lim_cdeg;
    cal.pan.center_us = 1500;
    cal.pan.min_us = 500;
    cal.pan.max_us = 2500;
    cal.pan.us_per_100deg = 800;
    cal.pan.direction = 1;

    cal.tilt.min_cdeg = -tilt_lim_cdeg;
    cal.tilt.max_cdeg = tilt_lim_cdeg;
    cal.tilt.center_us = 1500;
    cal.tilt.min_us = 500;
    cal.tilt.max_us = 2500;
    cal.tilt.us_per_100deg = 800;
    cal.tilt.direction = 1;
    return cal;
}

int main(void)
{
    OwlGroundGeom geom;
    OwlGroundGeomDefault(&geom);

    /* 1. Exact inverse geometry checks (tilt_ref = 0 deg horizontal). */
    int32_t pan = 0, tilt = 0;
    assert(OwlGroundPointToAngles(&geom, 0, 750, &pan, &tilt) == 0);
    assert(pan == 0 && tilt == -4500);
    assert(OwlGroundPointToAngles(&geom, 500, 500, &pan, &tilt) == 0);
    assert(abs(pan - 4500) <= 2);
    assert(OwlGroundPointToAngles(&geom, -500, 500, &pan, &tilt) == 0);
    assert(abs(pan + 4500) <= 2);
    assert(OwlGroundPointToAngles(&geom, 0, 0, &pan, &tilt) != 0);

    /* 2. 6x6 serpentine ordering with 36 unique points (Pan +-60, Tilt -75..+20). */
    OwlGroundScan scan;
    OwlGimbalCalibration wide = MakeWideCal(6000, 7500);
    wide.tilt.max_cdeg = 2000;
    assert(OwlGroundScanBuild(&scan, &geom, &wide, 0) == 0);
    assert(scan.count == 36);
    assert(scan.reachable_count == 36 && scan.oob_count == 0);
    assert(scan.points[0].row == 0 && scan.points[0].col == 0);
    assert(scan.points[5].row == 0 && scan.points[5].col == 5);
    assert(scan.points[6].row == 1 && scan.points[6].col == 5);
    assert(scan.points[11].row == 1 && scan.points[11].col == 0);
    for (uint16_t i = 0; i < scan.count; ++i) {
        for (uint16_t j = (uint16_t)(i + 1u); j < scan.count; ++j) {
            assert(!(scan.points[i].row == scan.points[j].row &&
                     scan.points[i].col == scan.points[j].col));
        }
    }

    /* 3. Tight limits mark unreachable points as OOB. */
    OwlGimbalCalibration tight = MakeWideCal(2000, 1500);
    assert(OwlGroundScanBuild(&scan, &geom, &tight, 0) == 0);
    assert(scan.count == 36 && scan.oob_count > 0);
    assert(scan.reachable_count + scan.oob_count == 36);

    /* 4. 5-point corners + center alignment sequence. */
    assert(OwlGroundScanBuild(&scan, &geom, &wide, 1) == 0);
    assert(scan.count == 5 && scan.corners_only == 1);
    assert(scan.points[4].x_mm == 0 && scan.points[4].y_mm == 800);

    /* 5. Invalid geometry rejected. */
    OwlGroundGeom bad = geom;
    bad.rows = 1;
    assert(OwlGroundScanBuild(&scan, &bad, &wide, 0) != 0);
    bad = geom;
    bad.y_far_mm = bad.y_near_mm;
    assert(OwlGroundScanBuild(&scan, &bad, &wide, 0) != 0);

    /* 6. Bilinear 5-point and 6x6 build from calibrated clockwise corners (TL, TR, BR, BL). */
    int32_t cp[4] = { -1200, 2800, 4200, -3200 };
    int32_t ct[4] = {  1000,  800, -1400, -1200 };
    assert(OwlGroundScanBuildFromCorners(&scan, &geom, &wide, cp, ct, 1) == 0);
    assert(scan.count == 5 && scan.reachable_count == 5);
    assert(scan.points[0].pan_cdeg == -3200 && scan.points[0].tilt_cdeg == -1200); /* BL */
    assert(scan.points[3].pan_cdeg == -1200 && scan.points[3].tilt_cdeg ==  1000); /* TL */
    assert(scan.points[4].pan_cdeg ==   650 && scan.points[4].tilt_cdeg ==  -200); /* center */

    assert(OwlGroundScanBuildFromCorners(&scan, &geom, &wide, cp, ct, 0) == 0);
    assert(scan.count == 36 && scan.reachable_count == 36 && scan.oob_count == 0);
    assert(scan.points[0].pan_cdeg == -3200 && scan.points[5].pan_cdeg == 4200);

    puts("Ground scan planner: OK");
    return 0;
}

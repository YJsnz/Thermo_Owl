#include "ground_scan.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void OwlGroundGeomDefault(OwlGroundGeom *geom)
{
    if (!geom) return;
    geom->height_mm = 750;
    geom->y_near_mm = 300;
    geom->y_far_mm = 1300;
    geom->x_half_mm = 500;
    geom->tilt_ref_cdeg = 4500; /* Servo 0 deg points 45 deg below horizontal */
    geom->rows = 6;
    geom->cols = 6;
    geom->dwell_ms = 350;
}

int OwlGroundPointToAngles(const OwlGroundGeom *geom,
                           int32_t x_mm, int32_t y_mm,
                           int32_t *out_pan_cdeg, int32_t *out_tilt_cdeg)
{
    if (!geom || !out_pan_cdeg || !out_tilt_cdeg) return -1;
    if (geom->height_mm <= 0 || y_mm <= 0) return -1;

    double pan_rad = atan2((double)x_mm, (double)y_mm);
    double r = hypot((double)x_mm, (double)y_mm);
    double pitch_down_rad = atan2((double)geom->height_mm, r);

    int32_t pan_cdeg = (int32_t)llround(pan_rad * (18000.0 / M_PI));
    int32_t pitch_down_cdeg = (int32_t)llround(pitch_down_rad * (18000.0 / M_PI));

    /* Positive tilt command raises beam toward horizontal (smaller pitch_down). */
    *out_pan_cdeg = pan_cdeg;
    *out_tilt_cdeg = geom->tilt_ref_cdeg - pitch_down_cdeg;
    return 0;
}

static void AddPoint(OwlGroundScan *scan, const OwlGroundGeom *geom,
                     const OwlGimbalCalibration *cal,
                     uint8_t row, uint8_t col, int32_t x_mm, int32_t y_mm)
{
    OwlScanPoint *pt = &scan->points[scan->count++];
    pt->row = row;
    pt->col = col;
    pt->x_mm = x_mm;
    pt->y_mm = y_mm;
    pt->pan_cdeg = 0;
    pt->tilt_cdeg = 0;
    pt->status = OWL_SCAN_PT_OOB;

    if (OwlGroundPointToAngles(geom, x_mm, y_mm, &pt->pan_cdeg, &pt->tilt_cdeg) != 0) {
        scan->oob_count++;
        return;
    }

    if (cal) {
        uint16_t p_us = 0, t_us = 0;
        if (OwlGimbalAngleToPulse(&cal->pan, pt->pan_cdeg, &p_us) != 0 ||
            OwlGimbalAngleToPulse(&cal->tilt, pt->tilt_cdeg, &t_us) != 0) {
            scan->oob_count++;
            return;
        }
    }

    pt->status = OWL_SCAN_PT_PENDING;
    scan->reachable_count++;
}

int OwlGroundScanBuild(OwlGroundScan *scan,
                       const OwlGroundGeom *geom,
                       const OwlGimbalCalibration *cal,
                       int corners_only)
{
    if (!scan || !geom) return -1;
    if (geom->height_mm <= 0 || geom->y_near_mm <= 0 || geom->y_far_mm <= geom->y_near_mm) return -1;
    if (geom->x_half_mm <= 0) return -1;
    if (geom->rows < OWL_SCAN_MIN_DIM || geom->rows > OWL_SCAN_MAX_DIM) return -1;
    if (geom->cols < OWL_SCAN_MIN_DIM || geom->cols > OWL_SCAN_MAX_DIM) return -1;

    memset(scan, 0, sizeof(*scan));
    scan->geom = *geom;
    scan->corners_only = corners_only ? 1u : 0u;

    if (corners_only) {
        int32_t y_mid = (geom->y_near_mm + geom->y_far_mm) / 2;
        uint8_t r_last = (uint8_t)(geom->rows - 1u);
        uint8_t c_last = (uint8_t)(geom->cols - 1u);
        AddPoint(scan, geom, cal, 0, 0, -geom->x_half_mm, geom->y_near_mm);
        AddPoint(scan, geom, cal, 0, c_last, geom->x_half_mm, geom->y_near_mm);
        AddPoint(scan, geom, cal, r_last, c_last, geom->x_half_mm, geom->y_far_mm);
        AddPoint(scan, geom, cal, r_last, 0, -geom->x_half_mm, geom->y_far_mm);
        AddPoint(scan, geom, cal, (uint8_t)(geom->rows / 2u), (uint8_t)(geom->cols / 2u), 0, y_mid);
        return 0;
    }

    for (uint8_t r = 0; r < geom->rows; ++r) {
        int32_t y_mm = geom->y_near_mm +
            (int32_t)(((int64_t)(geom->y_far_mm - geom->y_near_mm) * r) / (geom->rows - 1u));
        for (uint8_t i = 0; i < geom->cols; ++i) {
            uint8_t c = (r % 2u == 0u) ? i : (uint8_t)(geom->cols - 1u - i);
            int32_t x_mm = -geom->x_half_mm +
                (int32_t)(((int64_t)(2 * geom->x_half_mm) * c) / (geom->cols - 1u));
            AddPoint(scan, geom, cal, r, c, x_mm, y_mm);
        }
    }
    return 0;
}

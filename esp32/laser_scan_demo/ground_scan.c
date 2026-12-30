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
    geom->tilt_ref_cdeg = 0; /* Servo 0 deg points horizontally forward */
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

static void AddAnglePoint(OwlGroundScan *scan, const OwlGimbalCalibration *cal,
                          uint8_t row, uint8_t col, int32_t x_mm, int32_t y_mm,
                          int32_t pan_cdeg, int32_t tilt_cdeg)
{
    OwlScanPoint *pt = &scan->points[scan->count++];
    pt->row = row;
    pt->col = col;
    pt->x_mm = x_mm;
    pt->y_mm = y_mm;
    pt->pan_cdeg = pan_cdeg;
    pt->tilt_cdeg = tilt_cdeg;
    pt->status = OWL_SCAN_PT_OOB;

    if (cal) {
        uint16_t p_us = 0, t_us = 0;
        if (OwlGimbalAngleToPulse(&cal->pan, pan_cdeg, &p_us) != 0 ||
            OwlGimbalAngleToPulse(&cal->tilt, tilt_cdeg, &t_us) != 0) {
            scan->oob_count++;
            return;
        }
    }

    pt->status = OWL_SCAN_PT_PENDING;
    scan->reachable_count++;
}

static int32_t BilerpI32(double u, double v,
                         int32_t tl, int32_t tr, int32_t br, int32_t bl)
{
    double near_v = (1.0 - u) * (double)bl + u * (double)br;
    double far_v = (1.0 - u) * (double)tl + u * (double)tr;
    return (int32_t)llround((1.0 - v) * near_v + v * far_v);
}

int OwlGroundScanBuildFromCorners(OwlGroundScan *scan,
                                  const OwlGroundGeom *geom,
                                  const OwlGimbalCalibration *cal,
                                  const int32_t pan_cdeg[4],
                                  const int32_t tilt_cdeg[4],
                                  int corners_only)
{
    if (!scan || !geom || !pan_cdeg || !tilt_cdeg) return -1;
    if (geom->rows < OWL_SCAN_MIN_DIM || geom->rows > OWL_SCAN_MAX_DIM) return -1;
    if (geom->cols < OWL_SCAN_MIN_DIM || geom->cols > OWL_SCAN_MAX_DIM) return -1;

    memset(scan, 0, sizeof(*scan));
    scan->geom = *geom;
    scan->corners_only = corners_only ? 1u : 0u;

    /* Corner index: 0:TL, 1:TR, 2:BR, 3:BL (clockwise). */
    if (corners_only) {
        int32_t y_mid = (geom->y_near_mm + geom->y_far_mm) / 2;
        uint8_t r_last = (uint8_t)(geom->rows - 1u);
        uint8_t c_last = (uint8_t)(geom->cols - 1u);
        int32_t p_mid = (pan_cdeg[0] + pan_cdeg[1] + pan_cdeg[2] + pan_cdeg[3]) / 4;
        int32_t t_mid = (tilt_cdeg[0] + tilt_cdeg[1] + tilt_cdeg[2] + tilt_cdeg[3]) / 4;
        AddAnglePoint(scan, cal, 0, 0, -geom->x_half_mm, geom->y_near_mm, pan_cdeg[3], tilt_cdeg[3]);
        AddAnglePoint(scan, cal, 0, c_last, geom->x_half_mm, geom->y_near_mm, pan_cdeg[2], tilt_cdeg[2]);
        AddAnglePoint(scan, cal, r_last, c_last, geom->x_half_mm, geom->y_far_mm, pan_cdeg[1], tilt_cdeg[1]);
        AddAnglePoint(scan, cal, r_last, 0, -geom->x_half_mm, geom->y_far_mm, pan_cdeg[0], tilt_cdeg[0]);
        AddAnglePoint(scan, cal, (uint8_t)(geom->rows / 2u), (uint8_t)(geom->cols / 2u), 0, y_mid, p_mid, t_mid);
        return 0;
    }

    for (uint8_t r = 0; r < geom->rows; ++r) {
        double v = (double)r / (double)(geom->rows - 1u);
        int32_t y_mm = geom->y_near_mm +
            (int32_t)(((int64_t)(geom->y_far_mm - geom->y_near_mm) * r) / (geom->rows - 1u));
        for (uint8_t i = 0; i < geom->cols; ++i) {
            uint8_t c = (r % 2u == 0u) ? i : (uint8_t)(geom->cols - 1u - i);
            double u = (double)c / (double)(geom->cols - 1u);
            int32_t x_mm = -geom->x_half_mm +
                (int32_t)(((int64_t)(2 * geom->x_half_mm) * c) / (geom->cols - 1u));
            int32_t p = BilerpI32(u, v, pan_cdeg[0], pan_cdeg[1], pan_cdeg[2], pan_cdeg[3]);
            int32_t t = BilerpI32(u, v, tilt_cdeg[0], tilt_cdeg[1], tilt_cdeg[2], tilt_cdeg[3]);
            AddAnglePoint(scan, cal, r, c, x_mm, y_mm, p, t);
        }
    }
    return 0;
}

int OwlHomographyEval(const OwlHomography *hom, double u, double v,
                      int32_t *out_pan_cdeg, int32_t *out_tilt_cdeg)
{
    if (!hom || !hom->valid || !out_pan_cdeg || !out_tilt_cdeg) return -1;
    if (!isfinite(u) || !isfinite(v) || !isfinite(hom->tref_deg)) return -1;

    double a = hom->h[0] * u + hom->h[1] * v + hom->h[2];
    double b = hom->h[3] * u + hom->h[4] * v + hom->h[5];
    double w = hom->h[6] * u + hom->h[7] * v + 1.0;
    if (!isfinite(a) || !isfinite(b) || !isfinite(w) || w <= 0.05) return -1;

    double rx = a / w;
    double ry = b / w;
    double pan_rad = atan(rx);
    double tilt_rad = atan(ry * cos(pan_rad));
    double pan_deg = pan_rad * (180.0 / M_PI);
    double tilt_deg = tilt_rad * (180.0 / M_PI) + hom->tref_deg;
    if (!isfinite(pan_deg) || !isfinite(tilt_deg)) return -1;

    *out_pan_cdeg = (int32_t)llround(pan_deg * 100.0);
    *out_tilt_cdeg = (int32_t)llround(tilt_deg * 100.0);
    return 0;
}

int OwlGroundScanBuildFromHomography(OwlGroundScan *scan,
                                     const OwlGroundGeom *geom,
                                     const OwlGimbalCalibration *cal,
                                     const OwlHomography *hom,
                                     int corners_only)
{
    if (!scan || !geom || !hom || !hom->valid) return -1;
    if (geom->rows < OWL_SCAN_MIN_DIM || geom->rows > OWL_SCAN_MAX_DIM) return -1;
    if (geom->cols < OWL_SCAN_MIN_DIM || geom->cols > OWL_SCAN_MAX_DIM) return -1;

    memset(scan, 0, sizeof(*scan));
    scan->geom = *geom;
    scan->corners_only = corners_only ? 1u : 0u;

    if (corners_only) {
        static const double uv[5][2] = {
            {0.0, 0.0}, {1.0, 0.0}, {1.0, 1.0}, {0.0, 1.0}, {0.5, 0.5}
        };
        uint8_t r_last = (uint8_t)(geom->rows - 1u);
        uint8_t c_last = (uint8_t)(geom->cols - 1u);
        uint8_t rows[5] = {0, 0, r_last, r_last, (uint8_t)(geom->rows / 2u)};
        uint8_t cols[5] = {0, c_last, c_last, 0, (uint8_t)(geom->cols / 2u)};
        int32_t y_mid = (geom->y_near_mm + geom->y_far_mm) / 2;
        int32_t xs[5] = {-geom->x_half_mm, geom->x_half_mm, geom->x_half_mm, -geom->x_half_mm, 0};
        int32_t ys[5] = {geom->y_near_mm, geom->y_near_mm, geom->y_far_mm, geom->y_far_mm, y_mid};

        for (int i = 0; i < 5; ++i) {
            int32_t p = 0, t = 0;
            if (OwlHomographyEval(hom, uv[i][0], uv[i][1], &p, &t) != 0) {
                OwlScanPoint *pt = &scan->points[scan->count++];
                pt->row = rows[i]; pt->col = cols[i];
                pt->x_mm = xs[i]; pt->y_mm = ys[i];
                pt->status = OWL_SCAN_PT_OOB;
                scan->oob_count++;
            } else {
                AddAnglePoint(scan, cal, rows[i], cols[i], xs[i], ys[i], p, t);
            }
        }
        return 0;
    }

    for (uint8_t r = 0; r < geom->rows; ++r) {
        double v = (double)r / (double)(geom->rows - 1u);
        int32_t y_mm = geom->y_near_mm +
            (int32_t)(((int64_t)(geom->y_far_mm - geom->y_near_mm) * r) / (geom->rows - 1u));
        for (uint8_t i = 0; i < geom->cols; ++i) {
            uint8_t c = (r % 2u == 0u) ? i : (uint8_t)(geom->cols - 1u - i);
            double u = (double)c / (double)(geom->cols - 1u);
            int32_t x_mm = -geom->x_half_mm +
                (int32_t)(((int64_t)(2 * geom->x_half_mm) * c) / (geom->cols - 1u));
            int32_t p = 0, t = 0;
            if (OwlHomographyEval(hom, u, v, &p, &t) != 0) {
                OwlScanPoint *pt = &scan->points[scan->count++];
                pt->row = r; pt->col = c;
                pt->x_mm = x_mm; pt->y_mm = y_mm;
                pt->status = OWL_SCAN_PT_OOB;
                scan->oob_count++;
            } else {
                AddAnglePoint(scan, cal, r, c, x_mm, y_mm, p, t);
            }
        }
    }
    return 0;
}

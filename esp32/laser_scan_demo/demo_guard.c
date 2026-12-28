#include "demo_guard.h"

#include <errno.h>
#include <math.h>
#include <stdlib.h>

int OwlDemoIsCommandAllowed(OwlDemoMode mode, OwlDemoCommandKind cmd)
{
    if (cmd == OWL_CMD_HELP || cmd == OWL_CMD_STATUS ||
        cmd == OWL_CMD_PING || cmd == OWL_CMD_STOP) {
        return 1;
    }
    return (mode == OWL_DEMO_IDLE) ? 1 : 0;
}

int OwlDemoLineCharValid(uint8_t ch)
{
    if (ch == '\t' || ch == '\r' || ch == '\n') return 1;
    if (ch < 0x20u || ch >= 0x7Fu) return 0;
    return 1;
}

int OwlDemoParseU32Range(const char *s, uint32_t min_v, uint32_t max_v, uint32_t *out)
{
    if (!s || !*s || !out || min_v > max_v) return -1;
    for (const char *p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return -1;
    }
    errno = 0;
    char *end = NULL;
    unsigned long v = strtoul(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v > 0xFFFFFFFFul) return -1;
    uint32_t u = (uint32_t)v;
    if (u < min_v || u > max_v) return -1;
    *out = u;
    return 0;
}

static int ParseDoubleRange(const char *s, double min_v, double max_v, double *out)
{
    if (!s || !*s || !out) return -1;
    if (*s == ' ' || *s == '\t') return -1;
    errno = 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (errno != 0 || end == s || *end != '\0' || !isfinite(v)) return -1;
    if (v < min_v || v > max_v) return -1;
    *out = v;
    return 0;
}

int OwlDemoParseGeomArgs(const char *h_s, const char *y0_s, const char *y1_s,
                         const char *xh_s, const char *tref_s,
                         const char *rows_s, const char *cols_s,
                         OwlGroundGeom *out_geom)
{
    if (!out_geom) return -1;

    double h = 0.0, y0 = 0.0, y1 = 0.0, xh = 0.0, tref = 0.0;
    uint32_t rows = 0, cols = 0;

    if (ParseDoubleRange(h_s, 10.0, 500.0, &h) != 0) return -1;
    if (ParseDoubleRange(y0_s, 5.0, 500.0, &y0) != 0) return -1;
    if (ParseDoubleRange(y1_s, 5.0, 600.0, &y1) != 0) return -1;
    if (y1 <= y0) return -1;
    if (ParseDoubleRange(xh_s, 1.0, 300.0, &xh) != 0) return -1;
    if (ParseDoubleRange(tref_s, -180.0, 180.0, &tref) != 0) return -1;
    if (OwlDemoParseU32Range(rows_s, OWL_SCAN_MIN_DIM, OWL_SCAN_MAX_DIM, &rows) != 0) return -1;
    if (OwlDemoParseU32Range(cols_s, OWL_SCAN_MIN_DIM, OWL_SCAN_MAX_DIM, &cols) != 0) return -1;

    out_geom->height_mm = (int32_t)llround(h * 10.0);
    out_geom->y_near_mm = (int32_t)llround(y0 * 10.0);
    out_geom->y_far_mm = (int32_t)llround(y1 * 10.0);
    out_geom->x_half_mm = (int32_t)llround(xh * 10.0);
    out_geom->tilt_ref_cdeg = (int32_t)llround(tref * 100.0);
    out_geom->rows = (uint8_t)rows;
    out_geom->cols = (uint8_t)cols;
    return 0;
}

int OwlDemoWatchdogExpired(uint32_t now_ms, uint32_t last_hb_ms, uint32_t timeout_ms)
{
    if (timeout_ms == 0u) return 0;
    return ((uint32_t)(now_ms - last_hb_ms) >= timeout_ms) ? 1 : 0;
}

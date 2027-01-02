#include "oled_pages.h"
#include <stdio.h>
#include <string.h>

#define PLOT_X0       18
#define PLOT_X_NOW    102
#define PLOT_X_END    126
#define PLOT_Y_TOP    13
#define PLOT_Y_BOT    52
#define PLOT_HEIGHT   (PLOT_Y_BOT - PLOT_Y_TOP)

static int IsSeriesValid(const OwlOledSeries *s)
{
    return (s->count == 0u || s->points != NULL);
}

static int IsTempInRange(int32_t v)
{
    return v >= OWL_OLED_TEMP_MIN_CENTI_C && v <= OWL_OLED_TEMP_MAX_CENTI_C;
}

static int IsRhInRange(int32_t v)
{
    return v >= OWL_OLED_RH_MIN_PCT && v <= OWL_OLED_RH_MAX_PCT;
}

static int IsLuxInRange(int32_t v)
{
    return v >= 0 && v <= OWL_OLED_LUX_MAX;
}

static int IsKalmanValid(const OwlOledKalmanOverlay *k)
{
    return k->valid != 0u &&
           IsTempInRange(k->est_centi_c) &&
           IsTempInRange(k->pred_centi_c) &&
           k->sigma_centi_c >= 0 &&
           k->sigma_centi_c <= OWL_OLED_SIGMA_MAX_CENTI_C;
}

static void SetPx(uint8_t *frame, int x, int y)
{
    if (x >= 0 && x < OWL_OLED_WIDTH && y >= 0 && y < OWL_OLED_HEIGHT) {
        frame[(y / 8) * OWL_OLED_WIDTH + x] |= (uint8_t)(1u << (y % 8));
    }
}

static void DrawLine(uint8_t *frame, int x0, int y0, int x1, int y1, int dashed)
{
    int dx = (x1 >= x0) ? (x1 - x0) : (x0 - x1);
    int dy = (y1 >= y0) ? (y0 - y1) : (y1 - y0);
    int sx = (x0 < x1) ? 1 : -1;
    int sy = (y0 < y1) ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    for (;;) {
        if (!dashed || ((step / 2) % 2 == 0)) {
            SetPx(frame, x0, y0);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        step++;
    }
}

static const uint8_t *Glyph3x5(char ch)
{
    static const uint8_t digits[10][5] = {
        {7,5,5,5,7},{2,6,2,2,7},{7,1,7,4,7},{7,1,7,1,7},{5,5,7,1,1},
        {7,4,7,1,7},{7,4,7,5,7},{7,1,2,2,2},{7,5,7,5,7},{7,5,7,1,7}
    };
    static const uint8_t letters[26][5] = {
        {2,5,7,5,5},{6,5,6,5,6},{7,4,4,4,7},{6,5,5,5,6},{7,4,6,4,7},
        {7,4,6,4,4},{7,4,5,5,7},{5,5,7,5,5},{7,2,2,2,7},{1,1,1,5,7},
        {5,5,6,5,5},{4,4,4,4,7},{5,7,7,5,5},{5,7,7,7,5},{7,5,5,5,7},
        {7,5,7,4,4},{7,5,5,7,3},{6,5,6,5,5},{7,4,7,1,7},{7,2,2,2,2},
        {5,5,5,5,7},{5,5,5,5,2},{5,5,7,7,5},{5,5,2,5,5},{5,5,2,2,2},
        {7,1,2,4,7}
    };
    static const uint8_t dot[5]   = {0,0,0,0,2};
    static const uint8_t dash[5]  = {0,0,7,0,0};
    static const uint8_t colon[5] = {0,2,0,2,0};
    static const uint8_t pct[5]   = {5,1,2,4,5};
    static const uint8_t slash[5] = {1,1,2,4,4};
    static const uint8_t up[5]    = {2,5,0,0,0};
    static const uint8_t down[5]  = {0,0,0,5,2};
    static const uint8_t eq[5]    = {0,7,0,7,0};
    static const uint8_t bang[5]  = {2,2,2,0,2};
    static const uint8_t plus[5]  = {0,2,7,2,0};

    if (ch >= '0' && ch <= '9') return digits[ch - '0'];
    if (ch >= 'A' && ch <= 'Z') return letters[ch - 'A'];
    if (ch == 'v') return down;
    if (ch >= 'a' && ch <= 'z') return letters[ch - 'a'];
    switch (ch) {
        case '.': return dot;
        case '-': return dash;
        case ':': return colon;
        case '%': return pct;
        case '/': return slash;
        case '^': return up;
        case '=': return eq;
        case '!': return bang;
        case '+': return plus;
        default:  return NULL;
    }
}

static void DrawText(uint8_t *frame, int x, int y, const char *s)
{
    if (!s) return;
    for (; *s; ++s, x += 4) {
        const uint8_t *g = Glyph3x5(*s);
        if (!g) continue;
        for (int r = 0; r < 5; ++r) {
            for (int c = 0; c < 3; ++c) {
                if (g[r] & (1u << (2 - c))) {
                    SetPx(frame, x + c, y + r);
                }
            }
        }
    }
}

static void FormatWindowLabel(uint32_t win_s, char out[16])
{
    if (win_s >= 3600u) {
        uint32_t h = win_s / 3600u;
        if (h > 999u) h = 999u;
        (void)snprintf(out, 16, "%uH", (unsigned)h);
    } else {
        uint32_t m = (win_s + 30u) / 60u;
        if (m > 999u) m = 999u;
        (void)snprintf(out, 16, "%uM", (unsigned)m);
    }
}

static void FormatCentiC(int32_t centi_c, char out[16])
{
    if (!IsTempInRange(centi_c)) {
        (void)snprintf(out, 16, "--.-");
        return;
    }
    int64_t mag = (centi_c < 0) ? -(int64_t)centi_c : (int64_t)centi_c;
    int64_t tenths = (mag + 5) / 10;
    if (centi_c < 0 && tenths > 0) {
        (void)snprintf(out, 16, "-%d.%d", (int)(tenths / 10), (int)(tenths % 10));
    } else {
        (void)snprintf(out, 16, "%d.%d", (int)(tenths / 10), (int)(tenths % 10));
    }
}

static int MapY(int32_t val, int64_t low, int64_t high)
{
    if (high <= low) return PLOT_Y_BOT;
    if ((int64_t)val <= low) return PLOT_Y_BOT;
    if ((int64_t)val >= high) return PLOT_Y_TOP;
    int64_t num = (high - (int64_t)val) * PLOT_HEIGHT;
    int64_t den = high - low;
    return PLOT_Y_TOP + (int)((num + den / 2) / den);
}

static void DrawAxes(uint8_t *frame, int64_t low_label, int64_t high_label, int x_end)
{
    char lbl[24];
    (void)snprintf(lbl, sizeof(lbl), "%d", (int)high_label);
    DrawText(frame, 0, PLOT_Y_TOP, lbl);
    (void)snprintf(lbl, sizeof(lbl), "%d", (int)((low_label + high_label) / 2));
    DrawText(frame, 0, (PLOT_Y_TOP + PLOT_Y_BOT) / 2 - 2, lbl);
    (void)snprintf(lbl, sizeof(lbl), "%d", (int)low_label);
    DrawText(frame, 0, PLOT_Y_BOT - 4, lbl);

    DrawLine(frame, PLOT_X0 - 1, PLOT_Y_TOP, PLOT_X0 - 1, PLOT_Y_BOT, 0);
    DrawLine(frame, PLOT_X0 - 1, PLOT_Y_BOT, x_end, PLOT_Y_BOT, 0);
    for (int x = PLOT_X0 + 1; x <= x_end; x += 4) {
        SetPx(frame, x, (PLOT_Y_TOP + PLOT_Y_BOT) / 2);
    }
}

static void DrawTopDivider(uint8_t *frame)
{
    DrawLine(frame, 0, 10, OWL_OLED_WIDTH - 1, 10, 0);
}

static int PointInRange(int32_t val, int mode)
{
    if (mode == 0) return IsTempInRange(val);
    if (mode == 1) return IsRhInRange(val);
    return IsLuxInRange(val);
}

static void PlotSeries(uint8_t *frame, const OwlOledSeries *series,
                       uint32_t now_s, uint32_t win_s,
                       int x_start, int x_end, int64_t low, int64_t high,
                       int range_mode)
{
    if (!series || !series->points || series->count == 0u || win_s == 0u) return;
    uint32_t max_gap = series->max_gap_s ? series->max_gap_s : 6u;
    int have_prev = 0, prev_x = 0, prev_y = 0;
    uint32_t prev_sec = 0u;
    int width = x_end - x_start;

    for (size_t i = 0; i < series->count; ++i) {
        const OwlOledPoint *p = &series->points[i];
        uint32_t age = now_s - p->sec;
        if (!p->valid || age > win_s || !PointInRange(p->val, range_mode)) {
            have_prev = 0;
            continue;
        }
        int x = x_start + (int)(((uint64_t)(win_s - age) * (uint64_t)width + win_s / 2u) / win_s);
        int y = MapY(p->val, low, high);
        if (have_prev) {
            uint32_t dt = p->sec - prev_sec;
            if (dt > 0u && dt <= max_gap) {
                DrawLine(frame, prev_x, prev_y, x, y, 0);
            } else {
                SetPx(frame, x, y);
            }
        } else {
            SetPx(frame, x, y);
        }
        if (p->cusum_alarm) {
            SetPx(frame, x, y - 2);
            SetPx(frame, x - 1, y - 1);
            SetPx(frame, x + 1, y - 1);
        }
        prev_x = x;
        prev_y = y;
        prev_sec = p->sec;
        have_prev = 1;
    }
}

static void DrawBottomBanner(uint8_t *frame, const OwlOledSnapshot *snap,
                             const char *default_left, const char *default_mid,
                             const char *default_right)
{
    char buf[32];
    if (snap->need_calibration) {
        DrawText(frame, 18, 56, "NEED CAL!");
    } else if (snap->sensor_fault) {
        DrawText(frame, 18, 56, "DHT ERR");
    } else if (snap->scan_active) {
        unsigned pct = snap->scan_progress_pct > 100u ? 100u : snap->scan_progress_pct;
        (void)snprintf(buf, sizeof(buf), "SCAN %u%%", pct);
        DrawText(frame, 18, 56, buf);
    } else {
        if (default_left) DrawText(frame, 18, 56, default_left);
        if (default_mid) DrawText(frame, 68, 56, default_mid);
        if (default_right) DrawText(frame, 108, 56, default_right);
    }
}

static int64_t FloorTo500(int64_t v)
{
    if (v < 0) return -(((-v + 499) / 500) * 500);
    return (v / 500) * 500;
}

static int64_t CeilTo500(int64_t v)
{
    if (v <= 0) return (v / 500) * 500;
    return ((v + 499) / 500) * 500;
}

static void RenderTempPage(uint8_t *frame, const OwlOledSnapshot *snap)
{
    uint32_t win_s = snap->window_s ? snap->window_s : 300u;
    int kf_ok = IsKalmanValid(&snap->kalman);
    char top[64], wlbl[16], vbuf[16], pbuf[16];
    FormatWindowLabel(win_s, wlbl);

    if (snap->temp_valid && IsTempInRange(snap->temp_centi_c)) {
        FormatCentiC(snap->temp_centi_c, vbuf);
        if (kf_ok) {
            char tr = (snap->kalman.trend > 0) ? '^' : ((snap->kalman.trend < 0) ? 'v' : '=');
            FormatCentiC(snap->kalman.pred_centi_c, pbuf);
            (void)snprintf(top, sizeof(top), "T:%sC P:%s%c %s", vbuf, pbuf, tr, wlbl);
        } else {
            (void)snprintf(top, sizeof(top), "T:%sC %s", vbuf, wlbl);
        }
    } else {
        (void)snprintf(top, sizeof(top), "T:--.-C %s", wlbl);
    }
    DrawText(frame, 0, 2, top);
    DrawTopDivider(frame);

    int64_t low = 2000, high = 3000;
    for (size_t i = 0; i < snap->temp_series.count; ++i) {
        const OwlOledPoint *p = &snap->temp_series.points[i];
        if (!p->valid || (snap->now_s - p->sec) > win_s || !IsTempInRange(p->val)) continue;
        if ((int64_t)p->val < low) low = FloorTo500((int64_t)p->val);
        if ((int64_t)p->val > high) high = CeilTo500((int64_t)p->val);
    }
    if (kf_ok) {
        int64_t est = (int64_t)snap->kalman.est_centi_c;
        int64_t pred = (int64_t)snap->kalman.pred_centi_c;
        int64_t sig = (int64_t)snap->kalman.sigma_centi_c;
        int64_t s_lo = pred - sig;
        int64_t s_hi = pred + sig;
        if (est < s_lo) s_lo = est;
        if (est > s_hi) s_hi = est;
        if (s_lo < low) low = FloorTo500(s_lo);
        if (s_hi > high) high = CeilTo500(s_hi);
    }

    DrawAxes(frame, low / 100, high / 100, PLOT_X_END);
    PlotSeries(frame, &snap->temp_series, snap->now_s, win_s,
               PLOT_X0, PLOT_X_NOW - 1, low, high, 0);

    /* Vertical dotted divider at x = PLOT_X_NOW separating history and forecast */
    for (int y = PLOT_Y_TOP; y <= PLOT_Y_BOT; y += 2) {
        SetPx(frame, PLOT_X_NOW, y);
    }

    /* Forecast zone (x = 103..126): strictly blank when kalman is invalid */
    if (kf_ok) {
        int y_est = MapY(snap->kalman.est_centi_c, low, high);
        int y_pred = MapY(snap->kalman.pred_centi_c, low, high);
        DrawLine(frame, PLOT_X_NOW, y_est, PLOT_X_END, y_pred, 1);

        if (snap->kalman.sigma_centi_c > 0) {
            int span = PLOT_X_END - PLOT_X_NOW;
            for (int dx = 4; dx <= span; dx += 4) {
                int64_t mid = (int64_t)snap->kalman.est_centi_c +
                              (((int64_t)snap->kalman.pred_centi_c - (int64_t)snap->kalman.est_centi_c) * dx) / span;
                int64_t sig = ((int64_t)snap->kalman.sigma_centi_c * dx) / span;
                SetPx(frame, PLOT_X_NOW + dx, MapY((int32_t)(mid + sig), low, high));
                SetPx(frame, PLOT_X_NOW + dx, MapY((int32_t)(mid - sig), low, high));
            }
        }
    }

    char left_lbl[20], right_lbl[20];
    (void)snprintf(left_lbl, sizeof(left_lbl), "-%s", wlbl);
    if (kf_ok && snap->kalman.horizon_s > 0u) {
        uint32_t h = snap->kalman.horizon_s > 999u ? 999u : snap->kalman.horizon_s;
        (void)snprintf(right_lbl, sizeof(right_lbl), "+%uS", (unsigned)h);
    } else {
        right_lbl[0] = '\0';
    }
    DrawBottomBanner(frame, snap, left_lbl, "NOW", right_lbl);
}

static void RenderRhPage(uint8_t *frame, const OwlOledSnapshot *snap)
{
    uint32_t win_s = snap->window_s ? snap->window_s : 300u;
    char top[64], wlbl[16];
    FormatWindowLabel(win_s, wlbl);

    if (snap->rh_valid && IsRhInRange(snap->rh_percent) &&
        snap->temp_valid && IsTempInRange(snap->temp_centi_c) &&
        snap->rh_percent >= 1) {
        int32_t dp_c = (snap->temp_centi_c / 100) - ((100 - snap->rh_percent) / 5);
        (void)snprintf(top, sizeof(top), "RH:%d%% DP:%dC %s", (int)snap->rh_percent, (int)dp_c, wlbl);
    } else if (snap->rh_valid && IsRhInRange(snap->rh_percent)) {
        (void)snprintf(top, sizeof(top), "RH:%d%% %s", (int)snap->rh_percent, wlbl);
    } else {
        (void)snprintf(top, sizeof(top), "RH:--%% %s", wlbl);
    }
    DrawText(frame, 0, 2, top);
    DrawTopDivider(frame);
    DrawAxes(frame, 0, 100, PLOT_X_END);
    PlotSeries(frame, &snap->rh_series, snap->now_s, win_s,
               PLOT_X0, PLOT_X_END, 0, 100, 1);
    char left_lbl[20];
    (void)snprintf(left_lbl, sizeof(left_lbl), "-%s", wlbl);
    DrawBottomBanner(frame, snap, left_lbl, NULL, "NOW");
}

static void RenderLuxPage(uint8_t *frame, const OwlOledSnapshot *snap)
{
    uint32_t win_s = snap->window_s ? snap->window_s : 300u;
    char top[64], wlbl[16];
    FormatWindowLabel(win_s, wlbl);

    if (snap->lux_valid && snap->lux <= (uint32_t)OWL_OLED_LUX_MAX) {
        (void)snprintf(top, sizeof(top), "LUX:%u %s", (unsigned)snap->lux, wlbl);
    } else {
        (void)snprintf(top, sizeof(top), "LUX:---- %s", wlbl);
    }
    DrawText(frame, 0, 2, top);
    DrawTopDivider(frame);

    int64_t high = 200;
    for (size_t i = 0; i < snap->lux_series.count; ++i) {
        const OwlOledPoint *p = &snap->lux_series.points[i];
        if (!p->valid || (snap->now_s - p->sec) > win_s || !IsLuxInRange(p->val)) continue;
        if ((int64_t)p->val > high) {
            high = (((int64_t)p->val + 99) / 100) * 100;
        }
    }
    DrawAxes(frame, 0, high, PLOT_X_END);
    PlotSeries(frame, &snap->lux_series, snap->now_s, win_s,
               PLOT_X0, PLOT_X_END, 0, high, 2);
    char left_lbl[20];
    (void)snprintf(left_lbl, sizeof(left_lbl), "-%s", wlbl);
    DrawBottomBanner(frame, snap, left_lbl, NULL, "NOW");
}

static void RenderDiagPage(uint8_t *frame, const OwlOledSnapshot *snap)
{
    char line[64];
    const char *pol = (snap->diag.policy_name && snap->diag.policy_name[0])
                          ? snap->diag.policy_name : "ADS";
    (void)snprintf(line, sizeof(line), "SYS DIAG %s", snap->diag.hi_mode ? "HI" : "LC");
    DrawText(frame, 0, 2, line);
    DrawTopDivider(frame);

    (void)snprintf(line, sizeof(line), "POL:%.6s U:%u%%",
                   pol, (unsigned)(snap->diag.busy_util_pm / 10u));
    DrawText(frame, 0, 15, line);

    (void)snprintf(line, sizeof(line), "CMP:%u MS:%u",
                   (unsigned)snap->diag.completed_jobs, (unsigned)snap->diag.miss_jobs);
    DrawText(frame, 0, 27, line);

    (void)snprintf(line, sizeof(line), "DHT:%u/%u WF:%s",
                   (unsigned)snap->diag.dht_ok, (unsigned)snap->diag.dht_err,
                   snap->wifi_online ? "ON" : "OF");
    DrawText(frame, 0, 39, line);

    if (snap->need_calibration) {
        (void)snprintf(line, sizeof(line), "URT:%s SC:LK", snap->uart_online ? "OK" : "NO");
    } else if (snap->scan_active) {
        unsigned pct = snap->scan_progress_pct > 100u ? 100u : snap->scan_progress_pct;
        (void)snprintf(line, sizeof(line), "URT:%s SC:%u%%",
                       snap->uart_online ? "OK" : "NO", pct);
    } else {
        (void)snprintf(line, sizeof(line), "URT:%s SC:ID", snap->uart_online ? "OK" : "NO");
    }
    DrawText(frame, 0, 51, line);
}

int OwlRenderOledPage(uint8_t frame[OWL_OLED_BYTES], const OwlOledSnapshot *snap)
{
    if (!frame || !snap) return -1;
    if (!IsSeriesValid(&snap->temp_series) ||
        !IsSeriesValid(&snap->rh_series) ||
        !IsSeriesValid(&snap->lux_series)) {
        return -1;
    }
    memset(frame, 0, OWL_OLED_BYTES);
    switch (snap->page) {
        case OWL_TEMP_PAGE: RenderTempPage(frame, snap); return 0;
        case OWL_RH_PAGE:   RenderRhPage(frame, snap);   return 0;
        case OWL_LUX_PAGE:  RenderLuxPage(frame, snap);  return 0;
        case OWL_DIAG_PAGE: RenderDiagPage(frame, snap); return 0;
        default:            return -1;
    }
}

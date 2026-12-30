#include "square_smooth.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

void OwlSquareConfigDefault(OwlSquareConfig *cfg)
{
    if (!cfg) return;
    cfg->approach_ms = 1200u;
    cfg->edge_ms = 1500u;
    cfg->dwell_ms = 250u;
    cfg->return_ms = 800u;
    cfg->target_deg_s = 95.0f;
    cfg->lpf_alpha = 1.0f; /* Quintic profile is already C2 smooth; bypass EMA tail lag. */
    cfg->deadband_us = 0u; /* Zero deadband in motion avoids SG90 stick-slip; dwell locks exact pulse. */
}

/* Quintic minimum-jerk profile: zero velocity AND zero acceleration at u=0 and u=1. */
static float SCurve(float u)
{
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    return u * u * u * (10.0f + u * (-15.0f + 6.0f * u));
}

/* C1 trapezoidal velocity profile: short 12% accel/decel ramps with 76% constant cruise. */
static float TrapProfile(float u)
{
    const float r = 0.12f;
    const float v_max = 1.0f / (1.0f - r);
    if (u <= 0.0f) return 0.0f;
    if (u >= 1.0f) return 1.0f;
    if (u < r) {
        return 0.5f * (v_max / r) * u * u;
    }
    if (u <= 1.0f - r) {
        return 0.5f * v_max * r + v_max * (u - r);
    }
    float d = 1.0f - u;
    return 1.0f - 0.5f * (v_max / r) * d * d;
}

static uint16_t ClampU16(int32_t v, uint16_t lo, uint16_t hi)
{
    if (v < (int32_t)lo) return lo;
    if (v > (int32_t)hi) return hi;
    return (uint16_t)v;
}

static int CheckCorner(const OwlGroundGeom *geom, const OwlGimbalCalibration *cal,
                       int32_t x_mm, int32_t y_mm)
{
    int32_t pan = 0, tilt = 0;
    uint16_t pu = 0, tu = 0;
    if (OwlGroundPointToAngles(geom, x_mm, y_mm, &pan, &tilt) != 0) return -1;
    if (OwlGimbalAngleToPulse(&cal->pan, pan, &pu) != 0) return -1;
    if (OwlGimbalAngleToPulse(&cal->tilt, tilt, &tu) != 0) return -1;
    return 0;
}

static void ApplyTargetAngles(OwlSquareDemo *sq, int32_t pan, int32_t tilt, int lock_exact)
{
    uint16_t target_pan_us = sq->out_pan_us;
    uint16_t target_tilt_us = sq->out_tilt_us;
    if (OwlGimbalAngleToPulse(&sq->cal.pan, pan, &target_pan_us) != 0) return;
    if (OwlGimbalAngleToPulse(&sq->cal.tilt, tilt, &target_tilt_us) != 0) return;

    sq->cur_pan_cdeg = pan;
    sq->cur_tilt_cdeg = tilt;

    if (lock_exact) {
        sq->filt_pan_us = (float)target_pan_us;
        sq->filt_tilt_us = (float)target_tilt_us;
        sq->output_changed = 0u;
        if (target_pan_us != sq->out_pan_us || target_tilt_us != sq->out_tilt_us) {
            sq->out_pan_us = target_pan_us;
            sq->out_tilt_us = target_tilt_us;
            sq->output_changed = 1u;
        }
        return;
    }

    float a = sq->cfg.lpf_alpha;
    sq->filt_pan_us += a * ((float)target_pan_us - sq->filt_pan_us);
    sq->filt_tilt_us += a * ((float)target_tilt_us - sq->filt_tilt_us);

    uint16_t cand_pan = ClampU16((int32_t)lroundf(sq->filt_pan_us),
                                 sq->cal.pan.min_us, sq->cal.pan.max_us);
    uint16_t cand_tilt = ClampU16((int32_t)lroundf(sq->filt_tilt_us),
                                  sq->cal.tilt.min_us, sq->cal.tilt.max_us);

    int32_t dp = (int32_t)cand_pan - (int32_t)sq->out_pan_us;
    int32_t dt = (int32_t)cand_tilt - (int32_t)sq->out_tilt_us;
    const int32_t max_step_us = 25;
    int32_t peak = abs(dp) > abs(dt) ? abs(dp) : abs(dt);
    if (peak > max_step_us) {
        float scale = (float)max_step_us / (float)peak;
        cand_pan = ClampU16((int32_t)sq->out_pan_us + (int32_t)lroundf((float)dp * scale),
                            sq->cal.pan.min_us, sq->cal.pan.max_us);
        cand_tilt = ClampU16((int32_t)sq->out_tilt_us + (int32_t)lroundf((float)dt * scale),
                             sq->cal.tilt.min_us, sq->cal.tilt.max_us);
    }

    sq->output_changed = 0u;
    if (sq->cfg.deadband_us == 0u) {
        if (cand_pan != sq->out_pan_us || cand_tilt != sq->out_tilt_us) {
            sq->out_pan_us = cand_pan;
            sq->out_tilt_us = cand_tilt;
            sq->output_changed = 1u;
        }
    } else {
        if (abs((int32_t)cand_pan - (int32_t)sq->out_pan_us) >= (int32_t)sq->cfg.deadband_us) {
            sq->out_pan_us = cand_pan;
            sq->output_changed = 1u;
        }
        if (abs((int32_t)cand_tilt - (int32_t)sq->out_tilt_us) >= (int32_t)sq->cfg.deadband_us) {
            sq->out_tilt_us = cand_tilt;
            sq->output_changed = 1u;
        }
    }
}

static void ApplyTargetXY(OwlSquareDemo *sq, int32_t x_mm, int32_t y_mm, int lock_exact)
{
    sq->cur_x_mm = x_mm;
    sq->cur_y_mm = y_mm;

    int32_t pan = 0, tilt = 0;
    if (OwlGroundPointToAngles(&sq->geom, x_mm, y_mm, &pan, &tilt) != 0) return;
    ApplyTargetAngles(sq, pan, tilt, lock_exact);
}

int OwlSquareStart(OwlSquareDemo *sq,
                   const OwlGroundGeom *geom,
                   const OwlGimbalCalibration *cal,
                   const OwlSquareConfig *cfg,
                   uint8_t laps,
                   uint16_t init_pan_us,
                   uint16_t init_tilt_us,
                   uint32_t now_ms)
{
    if (!sq || !geom || !cal || laps == 0u || laps > 5u) return -1;
    if (geom->height_mm <= 0 || geom->y_near_mm <= 0 ||
        geom->y_far_mm <= geom->y_near_mm || geom->x_half_mm <= 0) {
        return -1;
    }

    int32_t cx[4] = { -geom->x_half_mm,  geom->x_half_mm,  geom->x_half_mm, -geom->x_half_mm };
    int32_t cy[4] = {  geom->y_near_mm,  geom->y_near_mm,  geom->y_far_mm,   geom->y_far_mm  };
    int32_t mid_x = 0;
    int32_t mid_y = (geom->y_near_mm + geom->y_far_mm) / 2;

    for (int i = 0; i < 4; ++i) {
        if (CheckCorner(geom, cal, cx[i], cy[i]) != 0) return -1;
    }
    if (CheckCorner(geom, cal, mid_x, mid_y) != 0) return -1;

    memset(sq, 0, sizeof(*sq));
    if (cfg) {
        sq->cfg = *cfg;
    } else {
        OwlSquareConfigDefault(&sq->cfg);
    }
    if (sq->cfg.lpf_alpha <= 0.0f || sq->cfg.lpf_alpha > 1.0f) {
        sq->cfg.lpf_alpha = 0.35f;
    }

    sq->geom = *geom;
    sq->cal = *cal;
    sq->total_laps = laps;
    sq->cur_lap = 0u;
    sq->cur_edge = 0u;
    sq->phase = OWL_SQ_APPROACH;
    sq->phase_start_ms = now_ms;

    for (int i = 0; i < 4; ++i) {
        sq->corners_x[i] = cx[i];
        sq->corners_y[i] = cy[i];
    }
    /* Compute constant-angular-speed duration per edge (clamped to [600, 2000] ms). */
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        int32_t p0 = 0, t0 = 0, p1 = 0, t1 = 0;
        uint32_t dur = sq->cfg.edge_ms ? sq->cfg.edge_ms : 1500u;
        if (sq->cfg.target_deg_s > 1.0f &&
            OwlGroundPointToAngles(geom, cx[i], cy[i], &p0, &t0) == 0 &&
            OwlGroundPointToAngles(geom, cx[j], cy[j], &p1, &t1) == 0) {
            int32_t dp = abs(p1 - p0);
            int32_t dt = abs(t1 - t0);
            float max_deg = (float)(dp > dt ? dp : dt) * 0.01f;
            float ms = (max_deg / sq->cfg.target_deg_s) * 1000.0f;
            if (ms < 500.0f) ms = 500.0f;
            if (ms > 2500.0f) ms = 2500.0f;
            dur = (uint32_t)lroundf(ms);
        }
        sq->edge_dur_ms[i] = dur;
    }
    sq->center_x = mid_x;
    sq->center_y = mid_y;
    sq->start_x_mm = mid_x;
    sq->start_y_mm = mid_y;
    sq->cur_x_mm = mid_x;
    sq->cur_y_mm = mid_y;

    uint16_t p0 = ClampU16((int32_t)init_pan_us, cal->pan.min_us, cal->pan.max_us);
    uint16_t t0 = ClampU16((int32_t)init_tilt_us, cal->tilt.min_us, cal->tilt.max_us);
    sq->filt_pan_us = (float)p0;
    sq->filt_tilt_us = (float)t0;
    sq->out_pan_us = p0;
    sq->out_tilt_us = t0;
    sq->output_changed = 1u;
    return 0;
}

int OwlSquareStartCorners(OwlSquareDemo *sq,
                          const OwlGroundGeom *geom,
                          const OwlGimbalCalibration *cal,
                          const OwlSquareConfig *cfg,
                          uint8_t laps,
                          const int32_t pan_cdeg[4],
                          const int32_t tilt_cdeg[4],
                          uint16_t init_pan_us,
                          uint16_t init_tilt_us,
                          uint32_t now_ms)
{
    if (!sq || !geom || !cal || !pan_cdeg || !tilt_cdeg || laps == 0u || laps > 5u) return -1;

    int32_t p_sum = 0, t_sum = 0;
    for (int i = 0; i < 4; ++i) {
        uint16_t pu = 0, tu = 0;
        if (OwlGimbalAngleToPulse(&cal->pan, pan_cdeg[i], &pu) != 0) return -1;
        if (OwlGimbalAngleToPulse(&cal->tilt, tilt_cdeg[i], &tu) != 0) return -1;
        p_sum += pan_cdeg[i];
        t_sum += tilt_cdeg[i];
    }
    int32_t cp = p_sum / 4;
    int32_t ct = t_sum / 4;
    uint16_t pu = 0, tu = 0;
    if (OwlGimbalAngleToPulse(&cal->pan, cp, &pu) != 0) return -1;
    if (OwlGimbalAngleToPulse(&cal->tilt, ct, &tu) != 0) return -1;

    memset(sq, 0, sizeof(*sq));
    if (cfg) {
        sq->cfg = *cfg;
    } else {
        OwlSquareConfigDefault(&sq->cfg);
    }
    if (sq->cfg.lpf_alpha <= 0.0f || sq->cfg.lpf_alpha > 1.0f) {
        sq->cfg.lpf_alpha = 1.0f;
    }

    sq->geom = *geom;
    sq->cal = *cal;
    sq->use_custom_angles = 1u;
    sq->total_laps = laps;
    sq->phase = OWL_SQ_APPROACH;
    sq->phase_start_ms = now_ms;

    /* Nominal display coordinates (clockwise TL -> TR -> BR -> BL). */
    sq->corners_x[0] = -geom->x_half_mm; sq->corners_y[0] = geom->y_far_mm;
    sq->corners_x[1] =  geom->x_half_mm; sq->corners_y[1] = geom->y_far_mm;
    sq->corners_x[2] =  geom->x_half_mm; sq->corners_y[2] = geom->y_near_mm;
    sq->corners_x[3] = -geom->x_half_mm; sq->corners_y[3] = geom->y_near_mm;

    for (int i = 0; i < 4; ++i) {
        sq->corner_pan_cdeg[i] = pan_cdeg[i];
        sq->corner_tilt_cdeg[i] = tilt_cdeg[i];
    }
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        uint32_t dur = sq->cfg.edge_ms ? sq->cfg.edge_ms : 1500u;
        if (sq->cfg.target_deg_s > 1.0f) {
            int32_t dp = abs(pan_cdeg[j] - pan_cdeg[i]);
            int32_t dt = abs(tilt_cdeg[j] - tilt_cdeg[i]);
            float max_deg = (float)(dp > dt ? dp : dt) * 0.01f;
            float ms = (max_deg / sq->cfg.target_deg_s) * 1000.0f;
            if (ms < 500.0f) ms = 500.0f;
            if (ms > 2500.0f) ms = 2500.0f;
            dur = (uint32_t)lroundf(ms);
        }
        sq->edge_dur_ms[i] = dur;
    }

    sq->center_x = 0;
    sq->center_y = (geom->y_near_mm + geom->y_far_mm) / 2;
    sq->center_pan_cdeg = cp;
    sq->center_tilt_cdeg = ct;
    sq->start_x_mm = sq->center_x;
    sq->start_y_mm = sq->center_y;
    sq->start_pan_cdeg = cp;
    sq->start_tilt_cdeg = ct;
    sq->cur_x_mm = sq->center_x;
    sq->cur_y_mm = sq->center_y;

    uint16_t p0 = ClampU16((int32_t)init_pan_us, cal->pan.min_us, cal->pan.max_us);
    uint16_t t0 = ClampU16((int32_t)init_tilt_us, cal->tilt.min_us, cal->tilt.max_us);
    sq->filt_pan_us = (float)p0;
    sq->filt_tilt_us = (float)t0;
    sq->out_pan_us = p0;
    sq->out_tilt_us = t0;
    sq->output_changed = 1u;
    return 0;
}

static const double kHomCornersUV[4][2] = {
    {0.0, 1.0}, /* 0: TL */
    {1.0, 1.0}, /* 1: TR */
    {1.0, 0.0}, /* 2: BR */
    {0.0, 0.0}, /* 3: BL */
};

static void ApplyTargetUV(OwlSquareDemo *sq, double u, double v, int lock_exact)
{
    sq->cur_x_mm = -sq->geom.x_half_mm + (int32_t)llround(2.0 * (double)sq->geom.x_half_mm * u);
    sq->cur_y_mm = sq->geom.y_near_mm + (int32_t)llround((double)(sq->geom.y_far_mm - sq->geom.y_near_mm) * v);
    int32_t pan = 0, tilt = 0;
    if (OwlHomographyEval(&sq->hom, u, v, &pan, &tilt) != 0) return;
    ApplyTargetAngles(sq, pan, tilt, lock_exact);
}

int OwlSquareStartHomography(OwlSquareDemo *sq,
                             const OwlGroundGeom *geom,
                             const OwlGimbalCalibration *cal,
                             const OwlSquareConfig *cfg,
                             uint8_t laps,
                             const OwlHomography *hom,
                             uint16_t init_pan_us,
                             uint16_t init_tilt_us,
                             uint32_t now_ms)
{
    if (!sq || !geom || !cal || !hom || !hom->valid || laps == 0u || laps > 5u) return -1;

    /* Validate a 5x5 grid over [0, 1]^2 so every edge and interior point stays within limits. */
    for (int r = 0; r <= 4; ++r) {
        double v = (double)r * 0.25;
        for (int c = 0; c <= 4; ++c) {
            double u = (double)c * 0.25;
            int32_t p = 0, t = 0;
            uint16_t pu = 0, tu = 0;
            if (OwlHomographyEval(hom, u, v, &p, &t) != 0) return -1;
            if (OwlGimbalAngleToPulse(&cal->pan, p, &pu) != 0) return -1;
            if (OwlGimbalAngleToPulse(&cal->tilt, t, &tu) != 0) return -1;
        }
    }

    memset(sq, 0, sizeof(*sq));
    if (cfg) {
        sq->cfg = *cfg;
    } else {
        OwlSquareConfigDefault(&sq->cfg);
    }
    if (sq->cfg.lpf_alpha <= 0.0f || sq->cfg.lpf_alpha > 1.0f) {
        sq->cfg.lpf_alpha = 1.0f;
    }

    sq->geom = *geom;
    sq->cal = *cal;
    sq->use_homography = 1u;
    sq->hom = *hom;
    sq->total_laps = laps;
    sq->phase = OWL_SQ_APPROACH;
    sq->phase_start_ms = now_ms;

    sq->corners_x[0] = -geom->x_half_mm; sq->corners_y[0] = geom->y_far_mm;
    sq->corners_x[1] =  geom->x_half_mm; sq->corners_y[1] = geom->y_far_mm;
    sq->corners_x[2] =  geom->x_half_mm; sq->corners_y[2] = geom->y_near_mm;
    sq->corners_x[3] = -geom->x_half_mm; sq->corners_y[3] = geom->y_near_mm;

    for (int i = 0; i < 4; ++i) {
        OwlHomographyEval(hom, kHomCornersUV[i][0], kHomCornersUV[i][1],
                          &sq->corner_pan_cdeg[i], &sq->corner_tilt_cdeg[i]);
    }
    for (int i = 0; i < 4; ++i) {
        int j = (i + 1) % 4;
        uint32_t dur = sq->cfg.edge_ms ? sq->cfg.edge_ms : 1500u;
        if (sq->cfg.target_deg_s > 1.0f) {
            int32_t dp = abs(sq->corner_pan_cdeg[j] - sq->corner_pan_cdeg[i]);
            int32_t dt = abs(sq->corner_tilt_cdeg[j] - sq->corner_tilt_cdeg[i]);
            float max_deg = (float)(dp > dt ? dp : dt) * 0.01f;
            float ms = (max_deg / sq->cfg.target_deg_s) * 1000.0f;
            if (ms < 500.0f) ms = 500.0f;
            if (ms > 2500.0f) ms = 2500.0f;
            dur = (uint32_t)lroundf(ms);
        }
        sq->edge_dur_ms[i] = dur;
    }

    sq->center_x = 0;
    sq->center_y = (geom->y_near_mm + geom->y_far_mm) / 2;
    sq->start_u = 0.5;
    sq->start_v = 0.5;
    sq->cur_x_mm = sq->center_x;
    sq->cur_y_mm = sq->center_y;

    uint16_t p0 = ClampU16((int32_t)init_pan_us, cal->pan.min_us, cal->pan.max_us);
    uint16_t t0 = ClampU16((int32_t)init_tilt_us, cal->tilt.min_us, cal->tilt.max_us);
    sq->filt_pan_us = (float)p0;
    sq->filt_tilt_us = (float)t0;
    sq->out_pan_us = p0;
    sq->out_tilt_us = t0;
    sq->output_changed = 1u;
    return 0;
}

void OwlSquareStop(OwlSquareDemo *sq)
{
    if (!sq) return;
    sq->phase = OWL_SQ_IDLE;
    sq->output_changed = 0u;
}

int OwlSquareTick(OwlSquareDemo *sq, uint32_t now_ms)
{
    if (!sq || sq->phase == OWL_SQ_IDLE || sq->phase == OWL_SQ_DONE) return 0;

    uint32_t elapsed = (uint32_t)(now_ms - sq->phase_start_ms);

    if (sq->phase == OWL_SQ_APPROACH) {
        uint32_t dur = sq->cfg.approach_ms ? sq->cfg.approach_ms : 1u;
        float u = (float)elapsed / (float)dur;
        if (u > 1.0f) u = 1.0f;
        float s = SCurve(u);
        int32_t x = sq->start_x_mm + (int32_t)lroundf((float)(sq->corners_x[0] - sq->start_x_mm) * s);
        int32_t y = sq->start_y_mm + (int32_t)lroundf((float)(sq->corners_y[0] - sq->start_y_mm) * s);
        if (sq->use_homography) {
            double uu = sq->start_u + (kHomCornersUV[0][0] - sq->start_u) * (double)s;
            double vv = sq->start_v + (kHomCornersUV[0][1] - sq->start_v) * (double)s;
            ApplyTargetUV(sq, uu, vv, u >= 1.0f);
        } else if (sq->use_custom_angles) {
            int32_t p = sq->start_pan_cdeg + (int32_t)lroundf((float)(sq->corner_pan_cdeg[0] - sq->start_pan_cdeg) * s);
            int32_t t = sq->start_tilt_cdeg + (int32_t)lroundf((float)(sq->corner_tilt_cdeg[0] - sq->start_tilt_cdeg) * s);
            sq->cur_x_mm = x;
            sq->cur_y_mm = y;
            ApplyTargetAngles(sq, p, t, u >= 1.0f);
        } else {
            ApplyTargetXY(sq, x, y, u >= 1.0f);
        }
        if (elapsed >= dur) {
            sq->phase = OWL_SQ_EDGE;
            sq->cur_edge = 0u;
            sq->phase_start_ms = now_ms;
        }
        return 1;
    }

    if (sq->phase == OWL_SQ_EDGE) {
        uint8_t i0 = sq->cur_edge;
        uint8_t i1 = (uint8_t)((sq->cur_edge + 1u) % 4u);
        uint32_t dur = sq->edge_dur_ms[i0] ? sq->edge_dur_ms[i0] : 1u;
        float u = (float)elapsed / (float)dur;
        if (u > 1.0f) u = 1.0f;
        float s = TrapProfile(u);
        int32_t x = sq->corners_x[i0] + (int32_t)lroundf((float)(sq->corners_x[i1] - sq->corners_x[i0]) * s);
        int32_t y = sq->corners_y[i0] + (int32_t)lroundf((float)(sq->corners_y[i1] - sq->corners_y[i0]) * s);
        if (sq->use_homography) {
            double uu = kHomCornersUV[i0][0] + (kHomCornersUV[i1][0] - kHomCornersUV[i0][0]) * (double)s;
            double vv = kHomCornersUV[i0][1] + (kHomCornersUV[i1][1] - kHomCornersUV[i0][1]) * (double)s;
            ApplyTargetUV(sq, uu, vv, u >= 1.0f);
        } else if (sq->use_custom_angles) {
            int32_t p = sq->corner_pan_cdeg[i0] + (int32_t)lroundf((float)(sq->corner_pan_cdeg[i1] - sq->corner_pan_cdeg[i0]) * s);
            int32_t t = sq->corner_tilt_cdeg[i0] + (int32_t)lroundf((float)(sq->corner_tilt_cdeg[i1] - sq->corner_tilt_cdeg[i0]) * s);
            sq->cur_x_mm = x;
            sq->cur_y_mm = y;
            ApplyTargetAngles(sq, p, t, u >= 1.0f);
        } else {
            ApplyTargetXY(sq, x, y, u >= 1.0f);
        }
        if (elapsed >= dur) {
            sq->phase = OWL_SQ_DWELL;
            sq->phase_start_ms = now_ms;
        }
        return 1;
    }

    if (sq->phase == OWL_SQ_DWELL) {
        /* Hold exact corner integer pulse with zero hunting/jitter. */
        uint8_t corner_idx = (uint8_t)((sq->cur_edge + 1u) % 4u);
        if (sq->use_homography) {
            ApplyTargetUV(sq, kHomCornersUV[corner_idx][0], kHomCornersUV[corner_idx][1], 1);
        } else if (sq->use_custom_angles) {
            sq->cur_x_mm = sq->corners_x[corner_idx];
            sq->cur_y_mm = sq->corners_y[corner_idx];
            ApplyTargetAngles(sq, sq->corner_pan_cdeg[corner_idx], sq->corner_tilt_cdeg[corner_idx], 1);
        } else {
            ApplyTargetXY(sq, sq->corners_x[corner_idx], sq->corners_y[corner_idx], 1);
        }
        if (elapsed >= sq->cfg.dwell_ms) {
            if (sq->cur_edge < 3u) {
                sq->cur_edge++;
                sq->phase = OWL_SQ_EDGE;
                sq->phase_start_ms = now_ms;
            } else if ((uint8_t)(sq->cur_lap + 1u) < sq->total_laps) {
                sq->cur_lap++;
                sq->cur_edge = 0u;
                sq->phase = OWL_SQ_EDGE;
                sq->phase_start_ms = now_ms;
            } else {
                sq->start_x_mm = sq->corners_x[0];
                sq->start_y_mm = sq->corners_y[0];
                sq->start_pan_cdeg = sq->corner_pan_cdeg[0];
                sq->start_tilt_cdeg = sq->corner_tilt_cdeg[0];
                sq->start_u = kHomCornersUV[0][0];
                sq->start_v = kHomCornersUV[0][1];
                sq->phase = OWL_SQ_RETURN_CENTER;
                sq->phase_start_ms = now_ms;
            }
        }
        return 1;
    }

    if (sq->phase == OWL_SQ_RETURN_CENTER) {
        uint32_t dur = sq->cfg.return_ms ? sq->cfg.return_ms : 1u;
        float u = (float)elapsed / (float)dur;
        if (u > 1.0f) u = 1.0f;
        float s = SCurve(u);
        int32_t x = sq->start_x_mm + (int32_t)lroundf((float)(sq->center_x - sq->start_x_mm) * s);
        int32_t y = sq->start_y_mm + (int32_t)lroundf((float)(sq->center_y - sq->start_y_mm) * s);
        if (sq->use_homography) {
            double uu = sq->start_u + (0.5 - sq->start_u) * (double)s;
            double vv = sq->start_v + (0.5 - sq->start_v) * (double)s;
            ApplyTargetUV(sq, uu, vv, u >= 1.0f);
        } else if (sq->use_custom_angles) {
            int32_t p = sq->start_pan_cdeg + (int32_t)lroundf((float)(sq->center_pan_cdeg - sq->start_pan_cdeg) * s);
            int32_t t = sq->start_tilt_cdeg + (int32_t)lroundf((float)(sq->center_tilt_cdeg - sq->start_tilt_cdeg) * s);
            sq->cur_x_mm = x;
            sq->cur_y_mm = y;
            ApplyTargetAngles(sq, p, t, u >= 1.0f);
        } else {
            ApplyTargetXY(sq, x, y, u >= 1.0f);
        }
        if (elapsed >= dur) {
            sq->phase = OWL_SQ_DONE;
        }
        return 1;
    }

    return 0;
}

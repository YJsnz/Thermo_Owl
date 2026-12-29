#include "kalman_temp.h"
#include "../../config/thermo_owl_config.h"

#include <math.h>
#include <string.h>

#define OWL_KF_MIN_S 1e-12
#define OWL_KF_MIN_INNOV 1e-9

void OwlKalmanTempConfigDefault(OwlKalmanTempConfig *cfg)
{
    if (!cfg) return;
    cfg->q = OWL_CFG_KF_Q;
    cfg->r_base = OWL_CFG_KF_R_BASE;
    cfg->p0_temp = OWL_CFG_KF_P0_TEMP;
    cfg->p0_vel = OWL_CFG_KF_P0_VEL;
    cfg->nis_outlier_thresh = OWL_CFG_KF_NIS_OUTLIER_THRESH;
    cfg->outlier_r_scale = OWL_CFG_KF_OUTLIER_R_SCALE;
    cfg->q_boost_scale = OWL_CFG_KF_Q_BOOST_SCALE;
    cfg->max_dt_s = OWL_CFG_KF_MAX_DT_S;
    cfg->consec_boost_count = OWL_CFG_KF_CONSEC_BOOST_COUNT;
    cfg->max_missing = OWL_CFG_KF_MAX_MISSING;
    cfg->require_cusum_for_q_boost = OWL_CFG_KF_REQUIRE_CUSUM_FOR_BOOST;
}

static int ConfigValid(const OwlKalmanTempConfig *cfg)
{
    if (!cfg) return 0;
    if (!isfinite(cfg->q) || cfg->q <= 0.0) return 0;
    if (!isfinite(cfg->r_base) || cfg->r_base <= 0.0) return 0;
    if (!isfinite(cfg->p0_temp) || cfg->p0_temp <= 0.0) return 0;
    if (!isfinite(cfg->p0_vel) || cfg->p0_vel <= 0.0) return 0;
    if (!isfinite(cfg->nis_outlier_thresh) || cfg->nis_outlier_thresh <= 0.0) return 0;
    if (!isfinite(cfg->outlier_r_scale) || cfg->outlier_r_scale < 1.0) return 0;
    if (!isfinite(cfg->q_boost_scale) || cfg->q_boost_scale < 1.0) return 0;
    if (!isfinite(cfg->max_dt_s) || cfg->max_dt_s <= 0.0) return 0;
    if (cfg->consec_boost_count == 0u || cfg->max_missing == 0u) return 0;
    return 1;
}

int OwlKalmanTempInit(OwlKalmanTemp *kf, const OwlKalmanTempConfig *cfg)
{
    if (!kf || !ConfigValid(cfg)) return -1;
    memset(kf, 0, sizeof(*kf));
    kf->cfg = *cfg;
    return 0;
}

void OwlKalmanTempReset(OwlKalmanTemp *kf)
{
    if (!kf) return;
    kf->initialized = 0u;
    kf->disconnected = 0u;
    kf->missing_count = 0u;
    kf->last_innov_sign = 0;
    kf->same_sign_count = 0u;
    kf->last_ts_ms = 0u;
    kf->temp_c = 0.0;
    kf->vel_c_s = 0.0;
    kf->p00 = 0.0;
    kf->p01 = 0.0;
    kf->p11 = 0.0;
}

static void SeedState(OwlKalmanTemp *kf, uint32_t now_ms, double temp_c)
{
    kf->initialized = 1u;
    kf->disconnected = 0u;
    kf->missing_count = 0u;
    kf->last_innov_sign = 0;
    kf->same_sign_count = 0u;
    kf->last_ts_ms = now_ms;
    kf->temp_c = temp_c;
    kf->vel_c_s = 0.0;
    kf->p00 = kf->cfg.p0_temp;
    kf->p01 = 0.0;
    kf->p11 = kf->cfg.p0_vel;
}

static int PredictStep(double t_in, double v_in,
                       double p00, double p01, double p11,
                       double dt, double q_eff,
                       double *t_p, double *v_p,
                       double *pp00, double *pp01, double *pp11)
{
    double dt2 = dt * dt;
    double dt3 = dt2 * dt;
    double tp = t_in + dt * v_in;
    double vp = v_in;
    double n00 = p00 + 2.0 * dt * p01 + dt2 * p11 + q_eff * (dt3 / 3.0);
    double n01 = p01 + dt * p11 + q_eff * (dt2 * 0.5);
    double n11 = p11 + q_eff * dt;

    if (!isfinite(tp) || !isfinite(vp) ||
        !isfinite(n00) || !isfinite(n01) || !isfinite(n11) ||
        n00 < 0.0 || n11 < 0.0) {
        return -1;
    }
    *t_p = tp;
    *v_p = vp;
    *pp00 = n00;
    *pp01 = n01;
    *pp11 = n11;
    return 0;
}

int OwlKalmanTempUpdate(OwlKalmanTemp *kf,
                        uint32_t now_ms,
                        double temp_c,
                        int cusum_hint,
                        OwlKalmanStepResult *out_res)
{
    if (!kf || !isfinite(temp_c) ||
        temp_c < OWL_CFG_TEMP_MIN_C || temp_c > OWL_CFG_TEMP_MAX_C) {
        return -1;
    }

    OwlKalmanStepResult res;
    memset(&res, 0, sizeof(res));
    res.raw_temp_c = temp_c;
    res.r_eff = kf->cfg.r_base;
    res.q_eff = kf->cfg.q;

    if (!kf->initialized || kf->disconnected) {
        SeedState(kf, now_ms, temp_c);
        res.est_temp_c = kf->temp_c;
        res.est_vel_c_s = kf->vel_c_s;
        res.reinitialized = 1u;
        if (out_res) *out_res = res;
        return 0;
    }

    uint32_t dt_ms = (uint32_t)(now_ms - kf->last_ts_ms);
    double dt = (double)dt_ms * 0.001;
    if (!isfinite(dt) || dt <= 0.0 || dt > kf->cfg.max_dt_s) {
        kf->error_count++;
        SeedState(kf, now_ms, temp_c);
        res.est_temp_c = kf->temp_c;
        res.est_vel_c_s = kf->vel_c_s;
        res.reinitialized = 1u;
        res.reset_on_error = 1u;
        if (out_res) *out_res = res;
        return -1;
    }

    int same_sign_ready = (kf->same_sign_count >= kf->cfg.consec_boost_count);
    int q_boost = kf->cfg.require_cusum_for_q_boost
                  ? (cusum_hint != 0 && same_sign_ready)
                  : (cusum_hint != 0 || same_sign_ready);
    double q_eff = q_boost ? (kf->cfg.q * kf->cfg.q_boost_scale) : kf->cfg.q;
    res.q_eff = q_eff;
    res.q_boosted = q_boost ? 1u : 0u;

    double tp = 0.0, vp = 0.0, pp00 = 0.0, pp01 = 0.0, pp11 = 0.0;
    if (PredictStep(kf->temp_c, kf->vel_c_s, kf->p00, kf->p01, kf->p11,
                    dt, q_eff, &tp, &vp, &pp00, &pp01, &pp11) != 0) {
        kf->error_count++;
        SeedState(kf, now_ms, temp_c);
        res.est_temp_c = kf->temp_c;
        res.est_vel_c_s = kf->vel_c_s;
        res.reinitialized = 1u;
        res.reset_on_error = 1u;
        if (out_res) *out_res = res;
        return -1;
    }

    double r_eff = kf->cfg.r_base;
    double innov = temp_c - tp;
    double s = pp00 + r_eff;
    if (!isfinite(s) || s <= OWL_KF_MIN_S) {
        kf->error_count++;
        SeedState(kf, now_ms, temp_c);
        res.est_temp_c = kf->temp_c;
        res.est_vel_c_s = kf->vel_c_s;
        res.reinitialized = 1u;
        res.reset_on_error = 1u;
        if (out_res) *out_res = res;
        return -1;
    }

    double nis = (innov * innov) / s;
    if (!isfinite(nis)) {
        kf->error_count++;
        SeedState(kf, now_ms, temp_c);
        res.est_temp_c = kf->temp_c;
        res.est_vel_c_s = kf->vel_c_s;
        res.reinitialized = 1u;
        res.reset_on_error = 1u;
        if (out_res) *out_res = res;
        return -1;
    }

    if (nis > kf->cfg.nis_outlier_thresh) {
        res.suspect = 1u;
        r_eff = kf->cfg.r_base * kf->cfg.outlier_r_scale;
        s = pp00 + r_eff;
        if (!isfinite(s) || s <= OWL_KF_MIN_S) {
            kf->error_count++;
            SeedState(kf, now_ms, temp_c);
            res.est_temp_c = kf->temp_c;
            res.est_vel_c_s = kf->vel_c_s;
            res.reinitialized = 1u;
            res.reset_on_error = 1u;
            if (out_res) *out_res = res;
            return -1;
        }
    }

    double k0 = pp00 / s;
    double k1 = pp01 / s;
    double t_new = tp + k0 * innov;
    double v_new = vp + k1 * innov;

    /* Joseph form: P = (I - K H) P_p (I - K H)^T + K R K^T with H = [1, 0]. */
    double a00 = 1.0 - k0;
    double a10 = -k1;
    double j00 = a00 * a00 * pp00 + k0 * k0 * r_eff;
    double j01 = a00 * (a10 * pp00 + pp01) + k0 * k1 * r_eff;
    double j10 = (a10 * pp00 + pp01) * a00 + k1 * k0 * r_eff;
    double j11 = a10 * (a10 * pp00 + pp01) + (a10 * pp01 + pp11) + k1 * k1 * r_eff;
    double sym01 = 0.5 * (j01 + j10);

    if (!isfinite(t_new) || !isfinite(v_new) ||
        !isfinite(j00) || !isfinite(sym01) || !isfinite(j11) ||
        j00 < 0.0 || j11 < 0.0) {
        kf->error_count++;
        SeedState(kf, now_ms, temp_c);
        res.est_temp_c = kf->temp_c;
        res.est_vel_c_s = kf->vel_c_s;
        res.reinitialized = 1u;
        res.reset_on_error = 1u;
        if (out_res) *out_res = res;
        return -1;
    }

    kf->temp_c = t_new;
    kf->vel_c_s = v_new;
    kf->p00 = j00;
    kf->p01 = sym01;
    kf->p11 = j11;
    kf->last_ts_ms = now_ms;
    kf->missing_count = 0u;

    int8_t sign = (innov > OWL_KF_MIN_INNOV) ? 1 : ((innov < -OWL_KF_MIN_INNOV) ? -1 : 0);
    if (sign != 0 && sign == kf->last_innov_sign) {
        if (kf->same_sign_count < 255u) kf->same_sign_count++;
    } else if (sign != 0) {
        kf->last_innov_sign = sign;
        kf->same_sign_count = 1u;
    } else {
        kf->last_innov_sign = 0;
        kf->same_sign_count = 0u;
    }

    res.est_temp_c = kf->temp_c;
    res.est_vel_c_s = kf->vel_c_s;
    res.innovation_c = innov;
    res.nis = nis;
    res.r_eff = r_eff;
    if (out_res) *out_res = res;
    return 0;
}

int OwlKalmanTempStepMissing(OwlKalmanTemp *kf, uint32_t now_ms)
{
    if (!kf) return -1;
    if (!kf->initialized || kf->disconnected) return 0;

    if (kf->missing_count < 255u) kf->missing_count++;
    if (kf->missing_count >= kf->cfg.max_missing) {
        kf->disconnected = 1u;
        return 0;
    }

    uint32_t dt_ms = (uint32_t)(now_ms - kf->last_ts_ms);
    double dt = (double)dt_ms * 0.001;
    if (!isfinite(dt) || dt <= 0.0 || dt > kf->cfg.max_dt_s) {
        kf->error_count++;
        kf->disconnected = 1u;
        return -1;
    }

    double tp = 0.0, vp = 0.0, pp00 = 0.0, pp01 = 0.0, pp11 = 0.0;
    if (PredictStep(kf->temp_c, kf->vel_c_s, kf->p00, kf->p01, kf->p11,
                    dt, kf->cfg.q, &tp, &vp, &pp00, &pp01, &pp11) != 0) {
        kf->error_count++;
        kf->disconnected = 1u;
        return -1;
    }

    kf->temp_c = tp;
    kf->vel_c_s = vp;
    kf->p00 = pp00;
    kf->p01 = pp01;
    kf->p11 = pp11;
    kf->last_ts_ms = now_ms;
    return 0;
}

int OwlKalmanTempPredict(const OwlKalmanTemp *kf,
                         double horizon_s,
                         double *out_temp_c,
                         double *out_var_c2)
{
    if (!kf || !kf->initialized || kf->disconnected ||
        !out_temp_c || !out_var_c2 ||
        !isfinite(horizon_s) || horizon_s < 0.0) {
        return -1;
    }

    double h = horizon_s;
    double t_pred = kf->temp_c + h * kf->vel_c_s;
    double v_pred = kf->p00 + 2.0 * h * kf->p01 + h * h * kf->p11 +
                    kf->cfg.q * (h * h * h / 3.0);
    if (!isfinite(t_pred) || !isfinite(v_pred) || v_pred < 0.0) return -1;

    *out_temp_c = t_pred;
    *out_var_c2 = v_pred;
    return 0;
}

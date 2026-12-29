#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "kalman_temp.h"
#include "../../config/thermo_owl_config.h"

int main(void)
{
    OwlKalmanTempConfig cfg;
    OwlKalmanTempConfigDefault(&cfg);
    assert(fabs(cfg.q - OWL_CFG_KF_Q) < 1e-18);
    assert(fabs(cfg.r_base - OWL_CFG_KF_R_BASE) < 1e-18);
    assert(cfg.max_missing == OWL_CFG_KF_MAX_MISSING);
    OwlKalmanTemp kf;
    OwlKalmanStepResult res;

    /* 1. Invalid config rejected. */
    OwlKalmanTempConfig bad = cfg;
    bad.q = 0.0;
    assert(OwlKalmanTempInit(&kf, &bad) != 0);
    bad = cfg;
    bad.r_base = NAN;
    assert(OwlKalmanTempInit(&kf, &bad) != 0);
    bad = cfg;
    bad.outlier_r_scale = 0.5;
    assert(OwlKalmanTempInit(&kf, &bad) != 0);

    /* 2. Init with legitimate 0.0 degC and negative temperatures. */
    assert(OwlKalmanTempInit(&kf, &cfg) == 0);
    assert(OwlKalmanTempUpdate(&kf, 1000u, 0.0, 0, &res) == 0);
    assert(res.reinitialized == 1u);
    assert(fabs(res.est_temp_c) < 1e-12);
    assert(fabs(res.est_vel_c_s) < 1e-12);
    assert(OwlKalmanTempUpdate(&kf, 3000u, -2.5, 0, &res) == 0);
    assert(res.est_temp_c < 0.0 && res.raw_temp_c == -2.5);

    /* 3. Steady-state smoothing & Joseph covariance invariants. */
    assert(OwlKalmanTempInit(&kf, &cfg) == 0);
    assert(OwlKalmanTempUpdate(&kf, 0u, 25.0, 0, &res) == 0);
    for (uint32_t i = 1; i <= 20; ++i) {
        double z = 25.0 + ((i % 2 == 0) ? 0.3 : -0.3);
        assert(OwlKalmanTempUpdate(&kf, i * 2000u, z, 0, &res) == 0);
        assert(kf.p00 >= 0.0 && kf.p11 >= 0.0);
        assert(isfinite(kf.p00) && isfinite(kf.p01) && isfinite(kf.p11));
    }
    assert(fabs(kf.temp_c - 25.0) < 0.2);

    /* 4. Single outlier preserves raw value, marks suspect, inflates R. */
    assert(OwlKalmanTempUpdate(&kf, 42000u, 35.0, 0, &res) == 0);
    assert(res.suspect == 1u);
    assert(res.raw_temp_c == 35.0);
    assert(res.r_eff > cfg.r_base);
    assert(kf.temp_c < 27.0);

    /* 5. Sustained same-sign innovations & CUSUM hint boost q. */
    assert(OwlKalmanTempInit(&kf, &cfg) == 0);
    assert(OwlKalmanTempUpdate(&kf, 0u, 20.0, 0, &res) == 0);
    for (uint32_t i = 1; i <= 5; ++i) {
        assert(OwlKalmanTempUpdate(&kf, i * 2000u, 20.0 + 0.5 * i, 0, &res) == 0);
    }
    assert(res.q_boosted == 1u);
    assert(res.q_eff > cfg.q);
    assert(OwlKalmanTempUpdate(&kf, 12000u, 23.0, 1, &res) == 0);
    assert(res.q_boosted == 1u);

    /* 6. Missing samples: limited predict, disconnect at 3, re-init on recovery. */
    assert(OwlKalmanTempInit(&kf, &cfg) == 0);
    assert(OwlKalmanTempUpdate(&kf, 0u, 24.0, 0, &res) == 0);
    assert(OwlKalmanTempStepMissing(&kf, 2000u) == 0 && kf.disconnected == 0u);
    assert(OwlKalmanTempStepMissing(&kf, 4000u) == 0 && kf.disconnected == 0u);
    assert(OwlKalmanTempStepMissing(&kf, 6000u) == 0 && kf.disconnected == 1u);
    assert(OwlKalmanTempUpdate(&kf, 8000u, 26.0, 0, &res) == 0);
    assert(res.reinitialized == 1u && fabs(res.est_temp_c - 26.0) < 1e-12);

    /* 7. Non-finite sample rejected & invalid dt resets cleanly. */
    assert(OwlKalmanTempUpdate(&kf, 10000u, INFINITY, 0, &res) != 0);
    assert(OwlKalmanTempUpdate(&kf, 8000u, 26.0, 0, &res) != 0); /* dt == 0 */
    assert(res.reset_on_error == 1u && kf.error_count == 1u);

    /* 8. uint32_t wrap-around & 30s/60s forecast variance monotonicity. */
    assert(OwlKalmanTempInit(&kf, &cfg) == 0);
    assert(OwlKalmanTempUpdate(&kf, 0xFFFFF830u, 22.0, 0, &res) == 0);
    assert(OwlKalmanTempUpdate(&kf, 0u, 22.2, 0, &res) == 0); /* dt = 2.0 s */
    double t30 = 0.0, v30 = 0.0, t60 = 0.0, v60 = 0.0;
    assert(OwlKalmanTempPredict(&kf, 30.0, &t30, &v30) == 0);
    assert(OwlKalmanTempPredict(&kf, 60.0, &t60, &v60) == 0);
    assert(isfinite(t30) && isfinite(t60));
    assert(v60 > v30 && v30 > 0.0);

    /* 9. Out-of-range finite temperature rejected (prevents DBL_MAX overflow). */
    assert(OwlKalmanTempUpdate(&kf, 2000u, 1e100, 0, &res) != 0);
    assert(OwlKalmanTempUpdate(&kf, 2000u, -100.0, 0, &res) != 0);

    /* 10. Strict AND mode: q boost requires BOTH consecutive innovations AND CUSUM hint. */
    OwlKalmanTempConfig strict = cfg;
    strict.require_cusum_for_q_boost = 1u;
    assert(OwlKalmanTempInit(&kf, &strict) == 0);
    assert(OwlKalmanTempUpdate(&kf, 0u, 20.0, 0, &res) == 0);
    for (uint32_t i = 1; i <= 5; ++i) {
        assert(OwlKalmanTempUpdate(&kf, i * 2000u, 20.0 + 0.5 * i, 0, &res) == 0);
    }
    assert(res.q_boosted == 0u);
    assert(OwlKalmanTempUpdate(&kf, 12000u, 23.0, 1, &res) == 0);
    assert(res.q_boosted == 1u);

    puts("Kalman temp estimator: OK");
    return 0;
}

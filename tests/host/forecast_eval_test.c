#include <assert.h>
#include <float.h>
#include <math.h>
#include <stdio.h>

#include "forecast_eval.h"
#include "kalman_temp.h"

int main(void)
{
    OwlForecastEval ev;
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);

    /* 1. Invalid period >= short horizon rejected; same-timestamp truth never matches. */
    assert(OwlForecastEvalInit(&ev, 60000u) != 0);
    assert(OwlForecastEvalInit(&ev, 30000u) != 0);
    assert(OwlForecastEvalInit(&ev, 0u) != 0);

    assert(OwlForecastEvalInit(&ev, 2000u) == 0);
    assert(OwlForecastEvalRegister(&ev, 100u, 30u, 1u, 22.0, 22.0, 22.0) == 0);
    assert(OwlForecastEvalObserveValid(&ev, 100u, 22.0) == 0);

    /* 2. Reject duplicate/backward timestamps and finite extreme values (DBL_MAX). */
    assert(OwlForecastEvalObserveValid(&ev, 100u, 22.0) != 0);
    assert(OwlForecastEvalObserveValid(&ev, 50u, 22.0) != 0);
    assert(OwlForecastEvalRegister(&ev, 200u, 30u, 1u, DBL_MAX, 22.0, 22.0) != 0);
    assert(OwlForecastEvalObserveValid(&ev, 300u, DBL_MAX) != 0);

    /* 3. Zero time variance falls back to hold value. */
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);
    double pred = 0.0;
    assert(OwlForecastEvalPushSample(&ev, 1000u, 22.0) == 0);
    assert(OwlForecastEvalPushSample(&ev, 1000u, 24.0) != 0); /* duplicate timestamp rejected */
    assert(OwlForecastEvalLinregPredict(&ev, 1000u, 22.0, 30.0, &pred) == 0);
    assert(fabs(pred - 22.0) < 1e-12);

    /* 4. Continuous 120s every-2s registration of BOTH 30s & 60s (122 total, 0 dropped). */
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);
    OwlKalmanTempConfig kcfg;
    OwlKalmanTempConfigDefault(&kcfg);
    kcfg.q = 1e-3;
    OwlKalmanTemp kf;
    assert(OwlKalmanTempInit(&kf, &kcfg) == 0);

    int reg_ok = 0;
    const double slope = 0.05; /* +0.05 degC/s */
    for (uint32_t s = 0; s <= 120; s += 2) {
        uint32_t now_ms = s * 1000u;
        double actual = 20.0 + slope * (double)s;

        OwlForecastEvalObserveValid(&ev, now_ms, actual);
        assert(OwlForecastEvalPushSample(&ev, now_ms, actual) == 0);
        assert(OwlKalmanTempUpdate(&kf, now_ms, actual, 0, NULL) == 0);

        double lin30 = 0.0, kf30 = 0.0, v30 = 0.0;
        double lin60 = 0.0, kf60 = 0.0, v60 = 0.0;
        assert(OwlForecastEvalLinregPredict(&ev, now_ms, actual, 30.0, &lin30) == 0);
        assert(OwlKalmanTempPredict(&kf, 30.0, &kf30, &v30) == 0);
        assert(OwlForecastEvalRegister(&ev, now_ms, 30u, 1u, actual, lin30, kf30) == 0);
        reg_ok++;

        assert(OwlForecastEvalLinregPredict(&ev, now_ms, actual, 60.0, &lin60) == 0);
        assert(OwlKalmanTempPredict(&kf, 60.0, &kf60, &v60) == 0);
        assert(OwlForecastEvalRegister(&ev, now_ms, 60u, 1u, actual, lin60, kf60) == 0);
        reg_ok++;
    }
    assert(reg_ok == 122);

    OwlForecastMetrics m_hold, m_lin, m_kf;
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_HOLD, &m_hold) == 0);
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_LINREG, &m_lin) == 0);
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_KALMAN, &m_kf) == 0);
    assert(m_hold.dropped_count == 0u && m_hold.missed_count == 0u);
    assert(m_hold.matched_count == 46u);
    assert(fabs(m_hold.coverage - 1.0) < 1e-12);
    assert(isfinite(m_hold.rmse) && isfinite(m_lin.rmse) && isfinite(m_kf.rmse));
    assert(m_lin.mae < m_hold.mae && m_kf.mae < m_hold.mae);

    assert(OwlForecastEvalGetMetrics(&ev, 60u, OWL_FCAST_HOLD, &m_hold) == 0);
    assert(OwlForecastEvalGetMetrics(&ev, 60u, OWL_FCAST_LINREG, &m_lin) == 0);
    assert(OwlForecastEvalGetMetrics(&ev, 60u, OWL_FCAST_KALMAN, &m_kf) == 0);
    assert(m_hold.dropped_count == 0u && m_hold.matched_count == 31u);
    assert(m_lin.mae < m_hold.mae && m_kf.mae < m_hold.mae);

    OwlForecastModel best = OWL_FCAST_HOLD;
    assert(OwlForecastEvalSelectBest(&ev, 30u, &best) == 0);
    assert(best != OWL_FCAST_HOLD);

    /* 5. Forced pending-slot overflow increments dropped_count & lowers coverage. */
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);
    for (uint32_t i = 0; i < OWL_FCAST_MAX_PENDING; ++i) {
        assert(OwlForecastEvalRegister(&ev, i, 30u, 1u, 22.0, 22.0, 22.0) == 0);
    }
    assert(OwlForecastEvalRegister(&ev, 200u, 30u, 1u, 22.0, 22.0, 22.0) != 0);
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_HOLD, &m_hold) == 0);
    assert(m_hold.dropped_count == 1u && fabs(m_hold.coverage) < 1e-12);

    /* 6. Missed forecast tracking & uint32_t wrap-around. */
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);
    assert(OwlForecastEvalRegister(&ev, 0xFFFFD8F0u, 30u, 1u, 20.0, 20.0, 20.0) == 0);
    OwlForecastEvalAdvanceTime(&ev, 0xFFFFD8F0u + 32000u);
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_HOLD, &m_hold) == 0);
    assert(m_hold.matched_count == 0u && m_hold.missed_count == 1u);
    assert(fabs(m_hold.coverage) < 1e-12);

    /* 7. Out-of-range model prediction (e.g. LINREG 180C) counts in dropped_count & coverage. */
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);
    assert(OwlForecastEvalRegister(&ev, 0u, 30u, 1u, 30.0, 180.0, 32.0) != 0);
    assert(OwlForecastEvalRegister(&ev, 2000u, 30u, 1u, 22.0, 22.5, 22.4) == 0);
    assert(OwlForecastEvalObserveValid(&ev, 32000u, 22.5) == 1);
    for (int m = 0; m < (int)OWL_FCAST_MODEL_COUNT; ++m) {
        assert(OwlForecastEvalGetMetrics(&ev, 30u, (OwlForecastModel)m, &m_hold) == 0);
        assert(m_hold.matched_count == 1u && m_hold.missed_count == 0u && m_hold.dropped_count == 1u);
        assert(fabs(m_hold.coverage - 0.5) < 1e-12);
    }

    puts("Forecast evaluator: OK");
    return 0;
}

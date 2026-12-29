#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "forecast_eval.h"
#include "kalman_temp.h"

int main(void)
{
    OwlForecastEval ev;
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);

    /* 1. Zero time variance falls back to hold value. */
    double pred = 0.0;
    assert(OwlForecastEvalPushSample(&ev, 1000u, 22.0) == 0);
    assert(OwlForecastEvalPushSample(&ev, 1000u, 24.0) == 0);
    assert(OwlForecastEvalLinregPredict(&ev, 1000u, 24.0, 30.0, &pred) == 0);
    assert(fabs(pred - 24.0) < 1e-12);

    /* 2. Linear ramp: pre-register 30s & 60s forecasts, score on arrival. */
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);
    OwlKalmanTempConfig kcfg;
    OwlKalmanTempConfigDefault(&kcfg);
    kcfg.q = 1e-3;
    OwlKalmanTemp kf;
    assert(OwlKalmanTempInit(&kf, &kcfg) == 0);

    const double slope = 0.05; /* +0.05 degC/s */
    for (uint32_t s = 0; s <= 120; s += 2) {
        uint32_t now_ms = s * 1000u;
        double actual = 20.0 + slope * (double)s;

        OwlForecastEvalObserveValid(&ev, now_ms, actual);
        assert(OwlForecastEvalPushSample(&ev, now_ms, actual) == 0);
        assert(OwlKalmanTempUpdate(&kf, now_ms, actual, 0, NULL) == 0);

        if (s == 30 || s == 60) {
            double lin30 = 0.0, kf30 = 0.0, v30 = 0.0;
            double lin60 = 0.0, kf60 = 0.0, v60 = 0.0;
            assert(OwlForecastEvalLinregPredict(&ev, now_ms, actual, 30.0, &lin30) == 0);
            assert(OwlKalmanTempPredict(&kf, 30.0, &kf30, &v30) == 0);
            assert(OwlForecastEvalRegister(&ev, now_ms, 30u, 1u, actual, lin30, kf30) == 0);

            assert(OwlForecastEvalLinregPredict(&ev, now_ms, actual, 60.0, &lin60) == 0);
            assert(OwlKalmanTempPredict(&kf, 60.0, &kf60, &v60) == 0);
            assert(OwlForecastEvalRegister(&ev, now_ms, 60u, 1u, actual, lin60, kf60) == 0);
        }
    }

    OwlForecastMetrics m_hold, m_lin, m_kf;
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_HOLD, &m_hold) == 0);
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_LINREG, &m_lin) == 0);
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_KALMAN, &m_kf) == 0);
    assert(m_hold.matched_count == 2u && m_hold.missed_count == 0u);
    assert(fabs(m_hold.coverage - 1.0) < 1e-12);
    assert(m_lin.mae < m_hold.mae && m_kf.mae < m_hold.mae);

    OwlForecastModel best = OWL_FCAST_HOLD;
    assert(OwlForecastEvalSelectBest(&ev, 30u, &best) == 0);
    assert(best != OWL_FCAST_HOLD);

    /* 3. Missed forecast tracking & uint32_t wrap-around. */
    assert(OwlForecastEvalInit(&ev, 2000u) == 0);
    assert(OwlForecastEvalRegister(&ev, 0xFFFFD8F0u, 30u, 1u, 20.0, 20.0, 20.0) == 0);
    OwlForecastEvalAdvanceTime(&ev, 0xFFFFD8F0u + 32000u);
    assert(OwlForecastEvalGetMetrics(&ev, 30u, OWL_FCAST_HOLD, &m_hold) == 0);
    assert(m_hold.matched_count == 0u && m_hold.missed_count == 1u);
    assert(fabs(m_hold.coverage) < 1e-12);

    puts("Forecast evaluator: OK");
    return 0;
}

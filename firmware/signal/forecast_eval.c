#include "forecast_eval.h"

#include <math.h>
#include <string.h>

static int HorizonIndex(uint32_t horizon_s)
{
    if (horizon_s == OWL_CFG_FCAST_HORIZON_SHORT_S) return 0;
    if (horizon_s == OWL_CFG_FCAST_HORIZON_LONG_S) return 1;
    return -1;
}

static int TempInRange(double t)
{
    return isfinite(t) && t >= OWL_CFG_TEMP_MIN_C && t <= OWL_CFG_TEMP_MAX_C;
}

int OwlForecastEvalInit(OwlForecastEval *ev, uint32_t sample_period_ms)
{
    if (!ev || sample_period_ms == 0u) return -1;
    if (OWL_CFG_FCAST_HORIZON_SHORT_S == 0u ||
        OWL_CFG_FCAST_HORIZON_LONG_S <= OWL_CFG_FCAST_HORIZON_SHORT_S ||
        OWL_CFG_FCAST_HORIZON_LONG_S > 86400u) {
        return -1;
    }
    if (sample_period_ms >= OWL_CFG_FCAST_HORIZON_SHORT_S * 1000u) {
        return -1;
    }
    memset(ev, 0, sizeof(*ev));
    ev->sample_period_ms = sample_period_ms;
    ev->linreg_window_ms = OWL_CFG_FCAST_LINREG_WINDOW_MS;
    return 0;
}

int OwlForecastEvalPushSample(OwlForecastEval *ev, uint32_t now_ms, double temp_c)
{
    if (!ev || !TempInRange(temp_c)) return -1;
    if (ev->has_last_push_ts && (int32_t)(now_ms - ev->last_push_ts_ms) <= 0) {
        return -1;
    }
    ev->has_last_push_ts = 1u;
    ev->last_push_ts_ms = now_ms;
    ev->hist[ev->hist_head].ts_ms = now_ms;
    ev->hist[ev->hist_head].temp_c = temp_c;
    ev->hist_head = (ev->hist_head + 1u) % OWL_FCAST_LINREG_CAP;
    if (ev->hist_count < OWL_FCAST_LINREG_CAP) ev->hist_count++;
    return 0;
}

int OwlForecastEvalLinregPredict(const OwlForecastEval *ev,
                                 uint32_t now_ms,
                                 double hold_temp_c,
                                 double horizon_s,
                                 double *out_pred_c)
{
    if (!ev || !out_pred_c || !isfinite(hold_temp_c) || !isfinite(horizon_s) || horizon_s < 0.0) {
        return -1;
    }

    uint32_t count = 0u;
    double sum_t = 0.0, sum_y = 0.0;
    double rel_t[OWL_FCAST_LINREG_CAP];
    double rel_y[OWL_FCAST_LINREG_CAP];

    for (uint32_t i = 0; i < ev->hist_count; ++i) {
        uint32_t idx = (ev->hist_head + OWL_FCAST_LINREG_CAP - 1u - i) % OWL_FCAST_LINREG_CAP;
        uint32_t age_ms = (uint32_t)(now_ms - ev->hist[idx].ts_ms);
        if (age_ms > ev->linreg_window_ms) continue;
        double t_s = -((double)age_ms * 0.001);
        double y = ev->hist[idx].temp_c;
        rel_t[count] = t_s;
        rel_y[count] = y;
        sum_t += t_s;
        sum_y += y;
        count++;
    }

    if (count < 2u) {
        *out_pred_c = hold_temp_c;
        return 0;
    }

    double t_bar = sum_t / (double)count;
    double y_bar = sum_y / (double)count;
    double num = 0.0, den = 0.0;
    for (uint32_t i = 0; i < count; ++i) {
        double dt = rel_t[i] - t_bar;
        num += dt * (rel_y[i] - y_bar);
        den += dt * dt;
    }

    if (!isfinite(den) || den <= 1e-9 || !isfinite(num)) {
        *out_pred_c = hold_temp_c;
        return 0;
    }

    double slope = num / den;
    double pred = y_bar + slope * (horizon_s - t_bar);
    if (!isfinite(pred)) {
        *out_pred_c = hold_temp_c;
        return 0;
    }
    *out_pred_c = pred;
    return 0;
}

int OwlForecastEvalRegister(OwlForecastEval *ev,
                            uint32_t now_ms,
                            uint32_t horizon_s,
                            uint32_t model_version,
                            double hold_pred_c,
                            double linreg_pred_c,
                            double kalman_pred_c)
{
    int hi = HorizonIndex(horizon_s);
    if (!ev || hi < 0) return -1;
    if (!TempInRange(hold_pred_c) || !TempInRange(linreg_pred_c) || !TempInRange(kalman_pred_c)) {
        for (int m = 0; m < (int)OWL_FCAST_MODEL_COUNT; ++m) {
            ev->stats[hi][m].dropped_count++;
        }
        return -1;
    }

    for (uint32_t i = 0; i < OWL_FCAST_MAX_PENDING; ++i) {
        if (!ev->pending[i].active) {
            ev->pending[i].horizon_s = horizon_s;
            ev->pending[i].model_version = model_version;
            ev->pending[i].issued_ms = now_ms;
            ev->pending[i].target_ms = now_ms + horizon_s * 1000u;
            ev->pending[i].pred_c[OWL_FCAST_HOLD] = hold_pred_c;
            ev->pending[i].pred_c[OWL_FCAST_LINREG] = linreg_pred_c;
            ev->pending[i].pred_c[OWL_FCAST_KALMAN] = kalman_pred_c;
            ev->pending[i].active = 1u;
            return 0;
        }
    }

    /* Count dropped forecasts for all 3 models so coverage is never inflated. */
    for (int m = 0; m < (int)OWL_FCAST_MODEL_COUNT; ++m) {
        ev->stats[hi][m].dropped_count++;
    }
    return -1;
}

static void ExpireEntry(OwlForecastEval *ev, OwlForecastEntry *e)
{
    int hi = HorizonIndex(e->horizon_s);
    if (hi >= 0) {
        for (int m = 0; m < (int)OWL_FCAST_MODEL_COUNT; ++m) {
            ev->stats[hi][m].missed_count++;
        }
    }
    e->active = 0u;
}

int OwlForecastEvalObserveValid(OwlForecastEval *ev, uint32_t now_ms, double actual_temp_c)
{
    if (!ev || !TempInRange(actual_temp_c)) return -1;
    if (ev->has_last_observe_ts && (int32_t)(now_ms - ev->last_observe_ts_ms) <= 0) {
        return -1;
    }
    ev->has_last_observe_ts = 1u;
    ev->last_observe_ts_ms = now_ms;

    uint32_t half_period = ev->sample_period_ms / 2u;
    int matched = 0;

    for (uint32_t i = 0; i < OWL_FCAST_MAX_PENDING; ++i) {
        OwlForecastEntry *e = &ev->pending[i];
        if (!e->active) continue;

        /* Ground truth must arrive strictly after forecast registration. */
        if ((int32_t)(now_ms - e->issued_ms) <= 0) continue;

        int32_t diff = (int32_t)(now_ms - e->target_ms);
        if (diff > (int32_t)half_period) {
            ExpireEntry(ev, e);
            continue;
        }
        if (diff >= -(int32_t)half_period && diff <= (int32_t)half_period) {
            int hi = HorizonIndex(e->horizon_s);
            if (hi >= 0) {
                double next_abs[OWL_FCAST_MODEL_COUNT];
                double next_sq[OWL_FCAST_MODEL_COUNT];
                int all_ok = 1;
                for (int m = 0; m < (int)OWL_FCAST_MODEL_COUNT; ++m) {
                    double err = actual_temp_c - e->pred_c[m];
                    double ae = fabs(err);
                    double se = err * err;
                    next_abs[m] = ev->stats[hi][m].abs_err_sum + ae;
                    next_sq[m] = ev->stats[hi][m].sq_err_sum + se;
                    if (!isfinite(ae) || !isfinite(se) ||
                        !isfinite(next_abs[m]) || !isfinite(next_sq[m])) {
                        all_ok = 0;
                        break;
                    }
                }
                if (all_ok) {
                    for (int m = 0; m < (int)OWL_FCAST_MODEL_COUNT; ++m) {
                        ev->stats[hi][m].matched_count++;
                        ev->stats[hi][m].abs_err_sum = next_abs[m];
                        ev->stats[hi][m].sq_err_sum = next_sq[m];
                    }
                    matched++;
                } else {
                    for (int m = 0; m < (int)OWL_FCAST_MODEL_COUNT; ++m) {
                        ev->stats[hi][m].dropped_count++;
                    }
                }
            }
            e->active = 0u;
        }
    }
    return matched;
}

void OwlForecastEvalAdvanceTime(OwlForecastEval *ev, uint32_t now_ms)
{
    if (!ev) return;
    uint32_t half_period = ev->sample_period_ms / 2u;
    for (uint32_t i = 0; i < OWL_FCAST_MAX_PENDING; ++i) {
        OwlForecastEntry *e = &ev->pending[i];
        if (!e->active) continue;
        int32_t diff = (int32_t)(now_ms - e->target_ms);
        if (diff > (int32_t)half_period) {
            ExpireEntry(ev, e);
        }
    }
}

int OwlForecastEvalGetMetrics(const OwlForecastEval *ev,
                              uint32_t horizon_s,
                              OwlForecastModel model,
                              OwlForecastMetrics *out_metrics)
{
    int hi = HorizonIndex(horizon_s);
    if (!ev || !out_metrics || hi < 0 || (int)model < 0 || (int)model >= (int)OWL_FCAST_MODEL_COUNT) {
        return -1;
    }

    const OwlForecastStats *st = &ev->stats[hi][(int)model];
    uint32_t total = st->matched_count + st->missed_count + st->dropped_count;
    out_metrics->matched_count = st->matched_count;
    out_metrics->missed_count = st->missed_count;
    out_metrics->dropped_count = st->dropped_count;
    out_metrics->coverage = total ? ((double)st->matched_count / (double)total) : 0.0;
    if (st->matched_count > 0u) {
        out_metrics->mae = st->abs_err_sum / (double)st->matched_count;
        out_metrics->rmse = sqrt(st->sq_err_sum / (double)st->matched_count);
    } else {
        out_metrics->mae = 0.0;
        out_metrics->rmse = 0.0;
    }
    return 0;
}

int OwlForecastEvalSelectBest(const OwlForecastEval *ev,
                              uint32_t horizon_s,
                              OwlForecastModel *out_best)
{
    int hi = HorizonIndex(horizon_s);
    if (!ev || !out_best || hi < 0) return -1;

    int found = 0;
    double best_mae = 0.0;
    OwlForecastModel best_m = OWL_FCAST_HOLD;

    for (int m = 0; m < (int)OWL_FCAST_MODEL_COUNT; ++m) {
        OwlForecastMetrics met;
        if (OwlForecastEvalGetMetrics(ev, horizon_s, (OwlForecastModel)m, &met) != 0) continue;
        if (met.matched_count == 0u) continue;
        if (!found || met.mae < best_mae) {
            found = 1;
            best_mae = met.mae;
            best_m = (OwlForecastModel)m;
        }
    }

    if (!found) return -1;
    *out_best = best_m;
    return 0;
}

#include "thermal_field.h"
#include "../../config/thermo_owl_config.h"

#include <math.h>
#include <string.h>

#define OWL_TF_EXACT_HIT_MM 1e-6
#define OWL_TF_MAX_NEIGHBOR_CAP 16u

void OwlFieldConfigDefault(OwlFieldConfig *cfg)
{
    if (!cfg) return;
    cfg->x_min_mm = OWL_CFG_FIELD_X_MIN_MM;
    cfg->x_max_mm = OWL_CFG_FIELD_X_MAX_MM;
    cfg->y_near_mm = OWL_CFG_FIELD_Y_NEAR_MM;
    cfg->y_far_mm = OWL_CFG_FIELD_Y_FAR_MM;
    cfg->tau_s = OWL_CFG_FIELD_TAU_S;
    cfg->v0_c2 = OWL_CFG_FIELD_V0_C2;
    cfg->a0_mm2 = OWL_CFG_FIELD_A0_MM2;
    cfg->eps_mm = OWL_CFG_FIELD_EPS_MM;
    cfg->support_radius_mm = OWL_CFG_FIELD_SUPPORT_RADIUS_MM;
    cfg->min_weight_sum = OWL_CFG_FIELD_MIN_WEIGHT_SUM;
    cfg->max_age_s = OWL_CFG_FIELD_MAX_AGE_S;
    cfg->min_neighbors = OWL_CFG_FIELD_MIN_NEIGHBORS;
    cfg->max_neighbors = OWL_CFG_FIELD_MAX_NEIGHBORS;
}

static int ConfigValid(const OwlFieldConfig *cfg)
{
    if (!cfg) return 0;
    if (!isfinite(cfg->x_min_mm) || !isfinite(cfg->x_max_mm) || cfg->x_max_mm <= cfg->x_min_mm) return 0;
    if (!isfinite(cfg->y_near_mm) || !isfinite(cfg->y_far_mm) || cfg->y_far_mm <= cfg->y_near_mm) return 0;
    if (!isfinite(cfg->tau_s) || cfg->tau_s <= 0.0) return 0;
    if (!isfinite(cfg->v0_c2) || cfg->v0_c2 <= 0.0) return 0;
    if (!isfinite(cfg->a0_mm2) || cfg->a0_mm2 <= 0.0) return 0;
    if (!isfinite(cfg->eps_mm) || cfg->eps_mm <= 0.0) return 0;
    if (!isfinite(cfg->support_radius_mm) || cfg->support_radius_mm <= 0.0) return 0;
    if (!isfinite(cfg->min_weight_sum) || cfg->min_weight_sum <= 0.0) return 0;
    if (!isfinite(cfg->max_age_s) || cfg->max_age_s <= 0.0) return 0;
    if (cfg->min_neighbors == 0u || cfg->max_neighbors < cfg->min_neighbors ||
        cfg->max_neighbors > OWL_TF_MAX_NEIGHBOR_CAP) {
        return 0;
    }
    return 1;
}

static int SampleUsable(const OwlFieldConfig *cfg,
                        const OwlFieldSample *s,
                        uint32_t now_ms,
                        double *out_age_s)
{
    if (!s || !s->valid) return 0;
    if (!isfinite(s->x_mm) || !isfinite(s->y_mm) ||
        !isfinite(s->surface_temp_c) ||
        !isfinite(s->variance_c2) || s->variance_c2 < 0.0 ||
        !isfinite(s->area_mm2) || s->area_mm2 < 0.0) {
        return 0;
    }
    if (s->surface_temp_c < OWL_CFG_TEMP_MIN_C || s->surface_temp_c > OWL_CFG_TEMP_MAX_C) {
        return 0;
    }
    int32_t age_ms = (int32_t)(now_ms - s->ts_ms);
    if (age_ms < 0) return 0; /* Reject future timestamps. */
    double age_s = (double)age_ms * 0.001;
    if (age_s > cfg->max_age_s) return 0; /* Reject expired samples. */
    if (out_age_s) *out_age_s = age_s;
    return 1;
}

static int16_t ToCentiC(double temp_c)
{
    double v = temp_c * 100.0;
    if (v > 32767.0) v = 32767.0;
    if (v < -32768.0) v = -32768.0;
    return (int16_t)llround(v);
}

static void SetValidBit(OwlThermalGrid *grid, uint32_t col, uint32_t row)
{
    uint32_t idx = row * OWL_TF_COLS + col;
    grid->valid[idx / 8u] |= (uint8_t)(1u << (idx % 8u));
}

int OwlFieldGridIsCovered(const OwlThermalGrid *grid, uint32_t col, uint32_t row)
{
    if (!grid || col >= OWL_TF_COLS || row >= OWL_TF_ROWS) return 0;
    uint32_t idx = row * OWL_TF_COLS + col;
    return (grid->valid[idx / 8u] & (uint8_t)(1u << (idx % 8u))) ? 1 : 0;
}

typedef struct {
    double dist_sq;
    double temp_c;
    double quality;
    double x_mm;
    double y_mm;
    uint32_t ts_ms;
} NeighborItem;

int OwlFieldReconstruct(const OwlFieldConfig *cfg,
                        const OwlFieldSample *samples,
                        size_t count,
                        uint32_t now_ms,
                        OwlThermalGrid *out_grid)
{
    if (!ConfigValid(cfg) || !out_grid) return -1;
    if (count > 0u && !samples) return -1;

    memset(out_grid, 0, sizeof(*out_grid));

    uint8_t have_ts = 0u;
    uint32_t first_ms = 0u, last_ms = 0u;
    uint16_t valid_count = 0u;

    for (size_t i = 0; i < count; ++i) {
        const OwlFieldSample *s = &samples[i];
        if (!SampleUsable(cfg, s, now_ms, NULL)) continue;
        valid_count++;
        if (!have_ts) {
            have_ts = 1u;
            first_ms = s->ts_ms;
            last_ms = s->ts_ms;
        } else {
            if ((int32_t)(s->ts_ms - first_ms) < 0) first_ms = s->ts_ms;
            if ((int32_t)(s->ts_ms - last_ms) > 0) last_ms = s->ts_ms;
        }
    }

    out_grid->first_ms = first_ms;
    out_grid->last_ms = last_ms;
    out_grid->valid_sample_count = valid_count;
    if (valid_count == 0u) {
        return 0;
    }

    double radius_sq = cfg->support_radius_mm * cfg->support_radius_mm;
    double eps_sq = cfg->eps_mm * cfg->eps_mm;
    double exact_sq = OWL_TF_EXACT_HIT_MM * OWL_TF_EXACT_HIT_MM;
    double dx_step = (cfg->x_max_mm - cfg->x_min_mm) / (double)(OWL_TF_COLS - 1u);
    double dy_step = (cfg->y_far_mm - cfg->y_near_mm) / (double)(OWL_TF_ROWS - 1u);

    for (uint32_t r = 0; r < OWL_TF_ROWS; ++r) {
        double gy = cfg->y_near_mm + (double)r * dy_step;
        for (uint32_t c = 0; c < OWL_TF_COLS; ++c) {
            double gx = cfg->x_min_mm + (double)c * dx_step;

            NeighborItem nb[OWL_TF_MAX_NEIGHBOR_CAP];
            uint8_t n_count = 0u;
            int exact_hit = 0;
            uint32_t best_exact_ts = 0u;
            double best_exact_ci = -1.0;
            double exact_temp = 0.0;

            for (size_t i = 0; i < count; ++i) {
                const OwlFieldSample *s = &samples[i];
                double age_s = 0.0;
                if (!SampleUsable(cfg, s, now_ms, &age_s)) continue;

                double dx = gx - s->x_mm;
                double dy = gy - s->y_mm;
                double d2 = dx * dx + dy * dy;
                if (d2 > radius_sq) continue;

                double ci = exp(-age_s / cfg->tau_s) /
                            ((1.0 + s->variance_c2 / cfg->v0_c2) *
                             (1.0 + s->area_mm2 / cfg->a0_mm2));
                if (!isfinite(ci) || ci <= 0.0) continue;

                if (d2 <= exact_sq) {
                    /* Deterministically pick newest exact hit; tie-break by higher quality. */
                    if (!exact_hit ||
                        (int32_t)(s->ts_ms - best_exact_ts) > 0 ||
                        (s->ts_ms == best_exact_ts && ci > best_exact_ci)) {
                        exact_hit = 1;
                        best_exact_ts = s->ts_ms;
                        best_exact_ci = ci;
                        exact_temp = s->surface_temp_c;
                    }
                    continue;
                }

                if (exact_hit) continue;

                /* Deduplicate by distinct spatial location (within exact_sq). */
                int dup_idx = -1;
                for (uint8_t k = 0; k < n_count; ++k) {
                    double sx = s->x_mm - nb[k].x_mm;
                    double sy = s->y_mm - nb[k].y_mm;
                    if (sx * sx + sy * sy <= exact_sq) {
                        dup_idx = (int)k;
                        break;
                    }
                }
                if (dup_idx >= 0) {
                    NeighborItem *cur = &nb[dup_idx];
                    if ((int32_t)(s->ts_ms - cur->ts_ms) > 0 ||
                        (s->ts_ms == cur->ts_ms && ci > cur->quality)) {
                        cur->dist_sq = d2;
                        cur->temp_c = s->surface_temp_c;
                        cur->quality = ci;
                        cur->x_mm = s->x_mm;
                        cur->y_mm = s->y_mm;
                        cur->ts_ms = s->ts_ms;
                        while (dup_idx > 0 && nb[dup_idx].dist_sq < nb[dup_idx - 1].dist_sq) {
                            NeighborItem tmp = nb[dup_idx];
                            nb[dup_idx] = nb[dup_idx - 1];
                            nb[dup_idx - 1] = tmp;
                            dup_idx--;
                        }
                        while ((uint8_t)(dup_idx + 1) < n_count &&
                               nb[dup_idx].dist_sq > nb[dup_idx + 1].dist_sq) {
                            NeighborItem tmp = nb[dup_idx];
                            nb[dup_idx] = nb[dup_idx + 1];
                            nb[dup_idx + 1] = tmp;
                            dup_idx++;
                        }
                    }
                    continue;
                }

                /* Insert into sorted nearest-neighbor list up to max_neighbors. */
                if (n_count < cfg->max_neighbors || d2 < nb[n_count - 1u].dist_sq) {
                    uint8_t pos = (n_count < cfg->max_neighbors) ? n_count : (uint8_t)(n_count - 1u);
                    while (pos > 0u && d2 < nb[pos - 1u].dist_sq) {
                        nb[pos] = nb[pos - 1u];
                        pos--;
                    }
                    nb[pos].dist_sq = d2;
                    nb[pos].temp_c = s->surface_temp_c;
                    nb[pos].quality = ci;
                    nb[pos].x_mm = s->x_mm;
                    nb[pos].y_mm = s->y_mm;
                    nb[pos].ts_ms = s->ts_ms;
                    if (n_count < cfg->max_neighbors) n_count++;
                }
            }

            if (exact_hit) {
                out_grid->centi_c[r][c] = ToCentiC(exact_temp);
                SetValidBit(out_grid, c, r);
                out_grid->covered_count++;
                continue;
            }

            if (n_count < cfg->min_neighbors) continue;

            double w_sum = 0.0, wt_sum = 0.0;
            for (uint8_t k = 0; k < n_count; ++k) {
                double w = nb[k].quality / (nb[k].dist_sq + eps_sq);
                w_sum += w;
                wt_sum += w * nb[k].temp_c;
            }
            if (!isfinite(w_sum) || !isfinite(wt_sum) || w_sum < cfg->min_weight_sum) continue;

            double t_est = wt_sum / w_sum;
            if (!isfinite(t_est)) continue;

            out_grid->centi_c[r][c] = ToCentiC(t_est);
            SetValidBit(out_grid, c, r);
            out_grid->covered_count++;
        }
    }

    return 0;
}

int OwlDewPointCalc(double air_temp_c, double rh_pct, double *out_dew_c)
{
    if (!out_dew_c || !isfinite(air_temp_c) || !isfinite(rh_pct)) return -1;
    if (air_temp_c < -40.0 || air_temp_c > 60.0) return -1;
    if (rh_pct <= 0.0 || rh_pct > 100.0) return -1;

    double g = log(rh_pct / 100.0) + (17.62 * air_temp_c) / (243.12 + air_temp_c);
    double denom = 17.62 - g;
    if (!isfinite(g) || !isfinite(denom) || fabs(denom) < 1e-9) return -1;

    double td = (243.12 * g) / denom;
    if (!isfinite(td)) return -1;
    *out_dew_c = td;
    return 0;
}

int OwlCondensationAssess(double surface_temp_c,
                          double air_temp_c,
                          double rh_pct,
                          double watch_band_c,
                          uint32_t env_ts_ms,
                          uint32_t now_ms,
                          uint32_t max_env_age_ms,
                          uint32_t low_conf_flags,
                          OwlDewRisk *out_risk)
{
    if (!out_risk || !isfinite(surface_temp_c) || !isfinite(watch_band_c) || watch_band_c < 0.0) {
        return -1;
    }
    if (surface_temp_c < OWL_CFG_TEMP_MIN_C || surface_temp_c > OWL_CFG_TEMP_MAX_C) {
        return -1;
    }

    double td = 0.0;
    if (OwlDewPointCalc(air_temp_c, rh_pct, &td) != 0) return -1;

    double margin = surface_temp_c - td;
    uint32_t flags = low_conf_flags;
    if (max_env_age_ms > 0u && (uint32_t)(now_ms - env_ts_ms) > max_env_age_ms) {
        flags |= OWL_DEW_FLAG_STALE_ENV;
    }

    out_risk->dew_point_c = td;
    out_risk->margin_c = margin;
    out_risk->env_ts_ms = env_ts_ms;
    out_risk->low_conf_flags = flags;
    if (margin < 0.0) {
        out_risk->level = OWL_DEW_RISK;
    } else if (margin <= watch_band_c) {
        out_risk->level = OWL_DEW_WATCH;
    } else {
        out_risk->level = OWL_DEW_SAFE;
    }
    return 0;
}

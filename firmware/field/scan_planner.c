#include "scan_planner.h"
#include "../../config/thermo_owl_config.h"

#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static double Clamp01(double v)
{
    if (!isfinite(v) || v <= 0.0) return 0.0;
    if (v >= 1.0) return 1.0;
    return v;
}

int OwlScanFootprint(double height_mm,
                     double r_mm,
                     double fov_full_deg,
                     double max_grazing_deg,
                     OwlFootprint *out_fp)
{
    if (!out_fp) return -1;
    if (!isfinite(height_mm) || height_mm <= 0.0) return -1;
    if (!isfinite(r_mm) || r_mm < 0.0) return -1;
    if (!isfinite(fov_full_deg) || fov_full_deg <= 0.0 || fov_full_deg >= 120.0) return -1;
    if (!isfinite(max_grazing_deg) || max_grazing_deg <= 0.0 || max_grazing_deg >= 90.0) return -1;

    double a = atan2(r_mm, height_mm);
    double b = (fov_full_deg * 0.5) * (M_PI / 180.0);
    double max_rad = max_grazing_deg * (M_PI / 180.0);

    if (a + b >= max_rad) return -1;

    double d0 = 2.0 * height_mm * tan(b);
    double near_mm = height_mm * tan(a - b);
    double far_mm = height_mm * tan(a + b);
    double len_mm = far_mm - near_mm;

    if (!isfinite(d0) || !isfinite(near_mm) || !isfinite(far_mm) ||
        !isfinite(len_mm) || len_mm <= 0.0) {
        return -1;
    }

    out_fp->axis_angle_deg = a * (180.0 / M_PI);
    out_fp->base_diam_mm = d0;
    out_fp->near_mm = near_mm;
    out_fp->far_mm = far_mm;
    out_fp->length_mm = len_mm;
    return 0;
}

int OwlScanBuildCoarseGrid(double x_min_mm, double x_max_mm,
                           double y_near_mm, double y_far_mm,
                           double height_mm, double fov_full_deg, double max_grazing_deg,
                           OwlCoarsePoint out_points[OWL_PLAN_COARSE_MAX])
{
    if (!out_points) return -1;
    if (!isfinite(x_min_mm) || !isfinite(x_max_mm) || x_max_mm <= x_min_mm) return -1;
    if (!isfinite(y_near_mm) || !isfinite(y_far_mm) || y_far_mm <= y_near_mm) return -1;

    int reachable_count = 0;
    uint32_t pid = 1u;

    for (uint8_t r = 0; r < OWL_PLAN_COARSE_DIM; ++r) {
        double y = y_near_mm + (y_far_mm - y_near_mm) * ((double)r / (double)(OWL_PLAN_COARSE_DIM - 1u));
        for (uint8_t i = 0; i < OWL_PLAN_COARSE_DIM; ++i) {
            uint8_t c = (r % 2u == 0u) ? i : (uint8_t)(OWL_PLAN_COARSE_DIM - 1u - i);
            double x = x_min_mm + (x_max_mm - x_min_mm) * ((double)c / (double)(OWL_PLAN_COARSE_DIM - 1u));
            double dist = hypot(x, y);

            OwlCoarsePoint *pt = &out_points[pid - 1u];
            pt->point_id = pid++;
            pt->row = r;
            pt->col = c;
            pt->x_mm = x;
            pt->y_mm = y;

            OwlFootprint fp;
            if (OwlScanFootprint(height_mm, dist, fov_full_deg, max_grazing_deg, &fp) == 0) {
                pt->footprint_len_mm = fp.length_mm;
                pt->reachable = 1u;
                reachable_count++;
            } else {
                pt->footprint_len_mm = 0.0;
                pt->reachable = 0u;
            }
        }
    }
    return reachable_count;
}

int OwlScanScoreCandidate(const OwlRefineCandidate *cand,
                          double *out_score_s,
                          double *out_priority)
{
    if (!cand || !out_score_s || !out_priority) return -1;
    if (!cand->reachable || cand->occluded) return -1;
    if (!isfinite(cand->cost_ms) || cand->cost_ms < OWL_CFG_SCAN_COST_EPS_MS) return -1;

    double g = Clamp01(cand->grad_norm);
    double d = Clamp01(cand->hist_diff_norm);
    double u = Clamp01(cand->uncert_norm);
    double a = Clamp01(cand->age_norm);

    double s = 0.0;
    if (cand->has_history) {
        double w_sum = OWL_CFG_SCAN_W_GRAD + OWL_CFG_SCAN_W_HIST +
                       OWL_CFG_SCAN_W_UNCERT + OWL_CFG_SCAN_W_AGE;
        if (w_sum <= 0.0) return -1;
        s = (OWL_CFG_SCAN_W_GRAD * g + OWL_CFG_SCAN_W_HIST * d +
             OWL_CFG_SCAN_W_UNCERT * u + OWL_CFG_SCAN_W_AGE * a) / w_sum;
    } else {
        double w_sum = OWL_CFG_SCAN_W_GRAD + OWL_CFG_SCAN_W_UNCERT + OWL_CFG_SCAN_W_AGE;
        if (w_sum <= 0.0) return -1;
        s = (OWL_CFG_SCAN_W_GRAD * g + OWL_CFG_SCAN_W_UNCERT * u +
             OWL_CFG_SCAN_W_AGE * a) / w_sum;
    }

    double cost = cand->cost_ms;
    double prio = s / cost;
    if (!isfinite(s) || !isfinite(prio)) return -1;

    *out_score_s = s;
    *out_priority = prio;
    return 0;
}

int OwlScanSelectRefinement(const OwlRefineCandidate *candidates,
                            size_t count,
                            double remaining_budget_ms,
                            OwlRefineSelection *out_sel,
                            size_t max_out)
{
    if (!out_sel || max_out == 0u || !isfinite(remaining_budget_ms) || remaining_budget_ms < 0.0) {
        return -1;
    }
    if (count > 0u && !candidates) return -1;
    if (remaining_budget_ms <= 0.0) return 0;

    int selected = 0;
    double budget = remaining_budget_ms;
    /* Track used indices (stack bitset for up to 256 candidates). */
    uint8_t used[32] = {0};
    if (count > 256u) return -1;

    while ((size_t)selected < max_out) {
        int best_idx = -1;
        double best_s = -1.0;
        double best_prio = -1.0;
        uint32_t best_pid = 0xFFFFFFFFu;

        for (size_t i = 0; i < count; ++i) {
            if (used[i / 8u] & (uint8_t)(1u << (i % 8u))) continue;
            const OwlRefineCandidate *c = &candidates[i];
            if (!c->reachable || c->occluded) continue;
            if (!isfinite(c->cost_ms) || c->cost_ms < OWL_CFG_SCAN_COST_EPS_MS || c->cost_ms > budget) continue;

            double s = 0.0, prio = 0.0;
            if (OwlScanScoreCandidate(c, &s, &prio) != 0) continue;

            if (best_idx < 0 || prio > best_prio + 1e-12 ||
                (fabs(prio - best_prio) <= 1e-12 && c->point_id < best_pid)) {
                best_idx = (int)i;
                best_s = s;
                best_prio = prio;
                best_pid = c->point_id;
            }
        }

        if (best_idx < 0) break;

        used[(size_t)best_idx / 8u] |= (uint8_t)(1u << ((size_t)best_idx % 8u));
        budget -= candidates[best_idx].cost_ms;
        out_sel[selected].point_id = candidates[best_idx].point_id;
        out_sel[selected].score_s = best_s;
        out_sel[selected].priority = best_prio;
        selected++;
    }

    return selected;
}

int OwlScanSubdivideQuad(double cx_mm, double cy_mm,
                         double half_w_mm, double half_h_mm,
                         double height_mm, double fov_full_deg, double max_grazing_deg,
                         double min_spacing_ratio,
                         OwlQuadChild out_children[4])
{
    if (!out_children) return -1;
    if (!isfinite(cx_mm) || !isfinite(cy_mm) ||
        !isfinite(half_w_mm) || half_w_mm <= 0.0 ||
        !isfinite(half_h_mm) || half_h_mm <= 0.0 ||
        !isfinite(min_spacing_ratio) || min_spacing_ratio <= 0.0) {
        return -1;
    }

    OwlFootprint parent_fp;
    if (OwlScanFootprint(height_mm, hypot(cx_mm, cy_mm), fov_full_deg, max_grazing_deg, &parent_fp) != 0) {
        return -1;
    }

    /* Child center spacing equals half_w_mm horizontally and half_h_mm vertically. */
    double min_spacing = (half_w_mm < half_h_mm) ? half_w_mm : half_h_mm;
    if (min_spacing < min_spacing_ratio * parent_fp.length_mm) {
        return -1;
    }

    double ox = half_w_mm * 0.5;
    double oy = half_h_mm * 0.5;
    double xs[4] = { cx_mm - ox, cx_mm + ox, cx_mm + ox, cx_mm - ox };
    double ys[4] = { cy_mm - oy, cy_mm - oy, cy_mm + oy, cy_mm + oy };

    for (int i = 0; i < 4; ++i) {
        OwlFootprint cfp;
        if (OwlScanFootprint(height_mm, hypot(xs[i], ys[i]), fov_full_deg, max_grazing_deg, &cfp) != 0) {
            return -1;
        }
        out_children[i].x_mm = xs[i];
        out_children[i].y_mm = ys[i];
        out_children[i].footprint_len_mm = cfp.length_mm;
    }
    return 0;
}

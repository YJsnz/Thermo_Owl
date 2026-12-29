#ifndef OWL_SCAN_PLANNER_H
#define OWL_SCAN_PLANNER_H

#include <stdint.h>
#include <stddef.h>

#define OWL_PLAN_COARSE_DIM 6u
#define OWL_PLAN_COARSE_MAX (OWL_PLAN_COARSE_DIM * OWL_PLAN_COARSE_DIM)

typedef struct {
    double axis_angle_deg;
    double base_diam_mm;    /* D0 = 2 * h * tan(b) */
    double near_mm;         /* h * tan(a - b) */
    double far_mm;          /* h * tan(a + b) */
    double length_mm;       /* L = far - near */
} OwlFootprint;

typedef struct {
    uint32_t point_id;
    uint8_t row;
    uint8_t col;
    double x_mm;
    double y_mm;
    double footprint_len_mm;
    uint8_t reachable;      /* 0 when grazing/occluded/invalid */
} OwlCoarsePoint;

typedef struct {
    uint32_t point_id;
    double x_mm;
    double y_mm;
    double grad_norm;       /* G in [0, 1] */
    double hist_diff_norm;  /* D in [0, 1] */
    double uncert_norm;     /* U in [0, 1] */
    double age_norm;        /* A in [0, 1] */
    double cost_ms;         /* t_move + t_settle + t_fresh + t_retry */
    uint8_t has_history;    /* 0 -> drop D and renormalize weights */
    uint8_t reachable;
    uint8_t occluded;
} OwlRefineCandidate;

typedef struct {
    uint32_t point_id;
    double score_s;
    double priority;
} OwlRefineSelection;

typedef struct {
    double x_mm;
    double y_mm;
    double footprint_len_mm;
} OwlQuadChild;

#ifdef __cplusplus
extern "C" {
#endif

/*
 * Computes circular-cone FOV footprint projected onto a flat floor.
 * Rejects grazing incidence where a + b >= max_grazing_deg or invalid inputs.
 */
int OwlScanFootprint(double height_mm,
                     double r_mm,
                     double fov_full_deg,
                     double max_grazing_deg,
                     OwlFootprint *out_fp);

/*
 * Builds a serpentine 6x6 coarse scan grid over [x_min_mm, x_max_mm] x [y_near_mm, y_far_mm],
 * checking FOV reachability at each point.
 * Returns number of reachable points, or -1 on invalid arguments.
 */
int OwlScanBuildCoarseGrid(double x_min_mm, double x_max_mm,
                           double y_near_mm, double y_far_mm,
                           double height_mm, double fov_full_deg, double max_grazing_deg,
                           OwlCoarsePoint out_points[OWL_PLAN_COARSE_MAX]);

/*
 * Computes S = wG*G + wD*D + wU*U + wA*A (drops D and renormalizes when !has_history)
 * and priority = S / max(cost_ms, OWL_CFG_SCAN_COST_EPS_MS).
 */
int OwlScanScoreCandidate(const OwlRefineCandidate *cand,
                          double *out_score_s,
                          double *out_priority);

/*
 * Greedily selects highest-priority reachable, unoccluded candidates that fit inside
 * remaining_budget_ms (deterministic tie-break by smaller point_id).
 * Returns count selected, or -1 on invalid arguments.
 */
int OwlScanSelectRefinement(const OwlRefineCandidate *candidates,
                            size_t count,
                            double remaining_budget_ms,
                            OwlRefineSelection *out_sel,
                            size_t max_out);

/*
 * Subdivides a cell (half_w_mm, half_h_mm) into 4 child centers only if the child
 * spacing is >= min_spacing_ratio * footprint_L and all 4 children pass FOV check.
 * Returns 0 on success (4 children written), -1 when refinement should stop.
 */
int OwlScanSubdivideQuad(double cx_mm, double cy_mm,
                         double half_w_mm, double half_h_mm,
                         double height_mm, double fov_full_deg, double max_grazing_deg,
                         double min_spacing_ratio,
                         OwlQuadChild out_children[4]);

#ifdef __cplusplus
}
#endif

#endif

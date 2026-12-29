#include <assert.h>
#include <math.h>
#include <stdio.h>

#include "scan_planner.h"

int main(void)
{
    /* 1. Spec check: h=750mm, fov=10 deg, r=500mm -> L ~ 190mm. */
    OwlFootprint fp;
    assert(OwlScanFootprint(750.0, 500.0, 10.0, 85.0, &fp) == 0);
    assert(fabs(fp.length_mm - 190.0) < 5.0);

    /* Grazing incidence rejected (a + b >= 85 deg). */
    assert(OwlScanFootprint(750.0, 10000.0, 10.0, 85.0, &fp) != 0);
    assert(OwlScanFootprint(0.0, 500.0, 10.0, 85.0, &fp) != 0);

    /* 2. 6x6 serpentine coarse grid. */
    OwlCoarsePoint coarse[OWL_PLAN_COARSE_MAX];
    int reach = OwlScanBuildCoarseGrid(-500.0, 500.0, 300.0, 1300.0, 750.0, 10.0, 85.0, coarse);
    assert(reach == 36);
    assert(coarse[0].row == 0 && coarse[0].col == 0);
    assert(coarse[5].row == 0 && coarse[5].col == 5);
    assert(coarse[6].row == 1 && coarse[6].col == 5);
    assert(coarse[11].row == 1 && coarse[11].col == 0);

    /* 3. Priority scoring with & without history renormalization. */
    OwlRefineCandidate c_hist = { 1u, 0, 0, 0.8, 0.4, 0.5, 0.2, 500.0, 1u, 1u, 0u };
    double s1 = 0.0, p1 = 0.0;
    assert(OwlScanScoreCandidate(&c_hist, &s1, &p1) == 0);
    assert(fabs(s1 - (0.35 * 0.8 + 0.30 * 0.4 + 0.20 * 0.5 + 0.15 * 0.2)) < 1e-9);

    OwlRefineCandidate c_nohist = { 2u, 0, 0, 1.0, 0.9, 1.0, 1.0, 500.0, 0u, 1u, 0u };
    double s2 = 0.0, p2 = 0.0;
    assert(OwlScanScoreCandidate(&c_nohist, &s2, &p2) == 0);
    assert(fabs(s2 - 1.0) < 1e-9);

    /* 4. Budget cutoff, occluded exclusion & deterministic tie-break by point_id. */
    OwlRefineCandidate list[4] = {
        { 10u, 0, 0, 0.8, 0.0, 0.8, 0.8, 400.0, 0u, 1u, 0u },
        {  5u, 0, 0, 0.8, 0.0, 0.8, 0.8, 400.0, 0u, 1u, 0u }, /* tie -> smaller id wins */
        {  2u, 0, 0, 1.0, 0.0, 1.0, 1.0, 100.0, 0u, 1u, 1u }, /* occluded -> skipped */
        {  8u, 0, 0, 0.9, 0.0, 0.9, 0.9, 900.0, 0u, 1u, 0u }, /* over budget */
    };
    OwlRefineSelection sel[4];
    int n_sel = OwlScanSelectRefinement(list, 4, 800.0, sel, 4);
    assert(n_sel == 2);
    assert(sel[0].point_id == 5u && sel[1].point_id == 10u);

    /* 5. Zero budget & zero/invalid cost rejected (never treated as free). */
    OwlRefineCandidate zero_cost[1] = {
        { 1u, 0, 0, 1.0, 0.0, 1.0, 1.0, 0.0, 0u, 1u, 0u },
    };
    assert(OwlScanScoreCandidate(&zero_cost[0], &s1, &p1) != 0);
    assert(OwlScanSelectRefinement(zero_cost, 1, 0.0, sel, 4) == 0);
    assert(OwlScanSelectRefinement(zero_cost, 1, 500.0, sel, 4) == 0);

    /* 6. Quadtree subdivision succeeds for large cell, stops when spacing < ratio * L. */
    OwlQuadChild children[4];
    assert(OwlScanSubdivideQuad(0.0, 500.0, 200.0, 200.0, 750.0, 10.0, 85.0, 0.5, children) == 0);
    assert(OwlScanSubdivideQuad(0.0, 500.0, 50.0, 50.0, 750.0, 10.0, 85.0, 0.5, children) != 0);

    puts("Scan planner: OK");
    return 0;
}

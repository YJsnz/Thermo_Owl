#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "thermal_field.h"
#include "../../esp32/tft_isotherm_demo/field_grid.h"

int main(void)
{
    OwlFieldConfig cfg;
    OwlFieldConfigDefault(&cfg);
    OwlThermalGrid grid;

    /* 1. Invalid config rejected. */
    OwlFieldConfig bad = cfg;
    bad.tau_s = 0.0;
    assert(OwlFieldReconstruct(&bad, NULL, 0, 0, &grid) != 0);

    /* 2. Legitimate 0.0 C and negative temperatures preserved, exact hit intact. */
    OwlFieldSample cold[4] = {
        { -500.0, 300.0,  0.0, 0.05, 10000.0, 1000u, 1u },
        { -300.0, 300.0, -2.0, 0.05, 10000.0, 1000u, 1u },
        { -500.0, 500.0,  0.0, 0.05, 10000.0, 1000u, 1u },
        { -300.0, 500.0, -1.0, 0.05, 10000.0, 1000u, 1u },
    };
    assert(OwlFieldReconstruct(&cfg, cold, 4, 2000u, &grid) == 0);
    assert(OwlFieldGridIsCovered(&grid, 0, 0) == 1);
    assert(grid.centi_c[0][0] == 0);      /* exact hit at (-500, 300) */
    assert(OwlFieldGridIsCovered(&grid, 6, 4) == 1);
    assert(grid.centi_c[4][6] == -100);   /* exact hit at (-300, 500) */
    /* Far corner (500, 1300) has insufficient neighbors -> stays unknown. */
    assert(OwlFieldGridIsCovered(&grid, OWL_TF_COLS - 1u, OWL_TF_ROWS - 1u) == 0);

    /* 3. Dense 6x6 grid with hot spot submits directly to ESP32 OwlFieldInbox. */
    OwlFieldSample samples[36];
    size_t idx = 0;
    for (int r = 0; r < 6; ++r) {
        double y = 300.0 + r * 200.0;
        for (int c = 0; c < 6; ++c) {
            double x = -500.0 + c * 200.0;
            double dx = x - 100.0, dy = y - 700.0;
            double t = 22.0 + 10.0 * exp(-(dx * dx + dy * dy) / 50000.0);
            samples[idx].x_mm = x;
            samples[idx].y_mm = y;
            samples[idx].surface_temp_c = t;
            samples[idx].variance_c2 = 0.04;
            samples[idx].area_mm2 = 20000.0;
            samples[idx].ts_ms = (uint32_t)(1000u + idx * 500u);
            samples[idx].valid = 1u;
            idx++;
        }
    }
    assert(OwlFieldReconstruct(&cfg, samples, 36, 20000u, &grid) == 0);
    assert(grid.covered_count == OWL_TF_POINTS);

    /* Check hot spot localization (100, 700) -> col=18, row=8. */
    int max_c = 0, max_r = 0;
    int16_t max_t = -32768;
    for (int r = 0; r < (int)OWL_TF_ROWS; ++r) {
        for (int c = 0; c < (int)OWL_TF_COLS; ++c) {
            if (grid.centi_c[r][c] > max_t) {
                max_t = grid.centi_c[r][c];
                max_c = c;
                max_r = r;
            }
        }
    }
    assert(abs(max_c - 18) <= 1 && abs(max_r - 8) <= 1);
    assert(max_t > 3000);

    /* Direct byte-level compatibility with ESP32 OwlFieldSubmit / OwlFieldTake. */
    OwlFieldInbox inbox = {0};
    OwlField display = {0};
    assert(OwlFieldSubmit(&inbox, &grid.centi_c[0][0], OWL_TF_POINTS,
                          grid.valid, OWL_TF_MASK_BYTES, 1u,
                          grid.first_ms, grid.last_ms, 36u, 36u));
    assert(OwlFieldTake(&inbox, &display));
    assert(display.centi_c[max_r][max_c] == max_t);

    /* 4. Age decay: fresh sample dominates stale sample at equidistant point. */
    OwlFieldSample aged[4] = {
        { -200.0, 800.0, 20.0, 0.01, 1000.0, 0u,      1u }, /* very old */
        {  200.0, 800.0, 30.0, 0.01, 1000.0, 300000u, 1u }, /* fresh */
        {    0.0, 600.0, 25.0, 0.01, 1000.0, 150000u, 1u },
        {    0.0,1000.0, 25.0, 0.01, 1000.0, 150000u, 1u },
    };
    assert(OwlFieldReconstruct(&cfg, aged, 4, 300000u, &grid) == 0);
    assert(OwlFieldGridIsCovered(&grid, 15, 10) == 1);
    assert(grid.centi_c[10][15] > 2600); /* pulled strongly toward fresh 30C */

    /* 5. Dew point (25C, 70%RH -> ~19.1C) & condensation risk levels + stale flag. */
    double td = 0.0;
    assert(OwlDewPointCalc(25.0, 70.0, &td) == 0);
    assert(fabs(td - 19.1) < 0.15);
    assert(OwlDewPointCalc(25.0, 0.0, &td) != 0);
    assert(OwlDewPointCalc(25.0, 101.0, &td) != 0);

    OwlDewRisk risk;
    assert(OwlCondensationAssess(18.0, 25.0, 70.0, 2.0, 1000u, 2000u, 10000u, 0u, &risk) == 0);
    assert(risk.level == OWL_DEW_RISK && risk.low_conf_flags == 0u);
    assert(OwlCondensationAssess(20.0, 25.0, 70.0, 2.0, 1000u, 2000u, 10000u, 0u, &risk) == 0);
    assert(risk.level == OWL_DEW_WATCH);
    assert(OwlCondensationAssess(24.0, 25.0, 70.0, 2.0, 1000u, 20000u, 10000u, 0u, &risk) == 0);
    assert(risk.level == OWL_DEW_SAFE && (risk.low_conf_flags & OWL_DEW_FLAG_STALE_ENV) != 0u);

    /* 6. Exact-hit picks newest valid sample, rejects future & expired samples. */
    OwlFieldSample revisit[3] = {
        { -500.0, 300.0, 20.0, 0.01, 1000.0, 1000u, 1u }, /* old */
        { -500.0, 300.0, 30.0, 0.01, 1000.0, 2000u, 1u }, /* newer -> must win */
        { -500.0, 300.0, 40.0, 0.01, 1000.0, 3000u, 1u }, /* future -> must reject */
    };
    assert(OwlFieldReconstruct(&cfg, revisit, 3, 2000u, &grid) == 0);
    assert(grid.valid_sample_count == 2u && grid.last_ms == 2000u);
    assert(OwlFieldGridIsCovered(&grid, 0, 0) == 1 && grid.centi_c[0][0] == 3000);
    assert(OwlFieldGridIsCovered(&grid, 1, 0) == 0); /* interpolation needs min_neighbors */

    /* Expired sample rejected. */
    OwlFieldSample expired[1] = {
        { -500.0, 300.0, 25.0, 0.01, 1000.0, 0u, 1u },
    };
    assert(OwlFieldReconstruct(&cfg, expired, 1, 700000u, &grid) == 0);
    assert(grid.valid_sample_count == 0u && OwlFieldGridIsCovered(&grid, 0, 0) == 0);

    /* 7. Repeated reads at the same coordinate do NOT count as 4 spatial neighbors. */
    OwlFieldSample dup4[4] = {
        { -500.0, 300.0, 20.0, 0.05, 10000.0, 1000u, 1u },
        { -500.0, 300.0, 22.0, 0.05, 10000.0, 2000u, 1u },
        { -500.0, 300.0, 25.0, 0.05, 10000.0, 3000u, 1u },
        { -500.0, 300.0, 31.5, 0.05, 10000.0, 4000u, 1u },
    };
    assert(OwlFieldReconstruct(&cfg, dup4, 4, 5000u, &grid) == 0);
    assert(grid.valid_sample_count == 4u);
    assert(grid.covered_count == 1u);
    assert(OwlFieldGridIsCovered(&grid, 0, 0) == 1 && grid.centi_c[0][0] == 3150);

    /* 5 repeated reads at one spot + 3 distinct spots -> still reaches 4 unique neighbors. */
    OwlFieldSample dup_plus3[8] = {
        { -500.0, 300.0, 20.0, 0.05, 10000.0, 1000u, 1u },
        { -500.0, 300.0, 22.0, 0.05, 10000.0, 2000u, 1u },
        { -500.0, 300.0, 24.0, 0.05, 10000.0, 3000u, 1u },
        { -500.0, 300.0, 26.0, 0.05, 10000.0, 4000u, 1u },
        { -500.0, 300.0, 30.0, 0.05, 10000.0, 5000u, 1u },
        { -300.0, 300.0, 25.0, 0.05, 10000.0, 5000u, 1u },
        { -500.0, 500.0, 25.0, 0.05, 10000.0, 5000u, 1u },
        { -300.0, 500.0, 25.0, 0.05, 10000.0, 5000u, 1u },
    };
    assert(OwlFieldReconstruct(&cfg, dup_plus3, 8, 6000u, &grid) == 0);
    assert(grid.valid_sample_count == 8u);
    assert(grid.covered_count > 4u);

    puts("Thermal field & dew risk: OK");
    return 0;
}

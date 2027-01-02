#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "oled_pages.h"

static int PixelAt(const uint8_t *frame, int x, int y)
{
    return (frame[(y / 8) * OWL_OLED_WIDTH + x] >> (y % 8)) & 1;
}

static unsigned CountPixels(const uint8_t *frame, int x0, int y0, int x1, int y1)
{
    unsigned n = 0u;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            if (PixelAt(frame, x, y)) n++;
        }
    }
    return n;
}

int main(void)
{
    uint8_t f1[OWL_OLED_BYTES], f2[OWL_OLED_BYTES], f3[OWL_OLED_BYTES];
    OwlOledSnapshot snap;
    memset(&snap, 0, sizeof(snap));

    /* 1. Invalid argument checks */
    assert(OwlRenderOledPage(NULL, &snap) == -1);
    assert(OwlRenderOledPage(f1, NULL) == -1);
    snap.page = (OwlOledPage)99;
    assert(OwlRenderOledPage(f1, &snap) == -1);

    /* 2. Temp page: valid 0.0C, gap break, Kalman forecast present vs absent */
    static const OwlOledPoint temp_pts[] = {
        { 100u, 2200, 1, 0 },
        { 103u, 2300, 1, 0 },
        { 106u, 2400, 0, 0 }, /* missing -> must break line */
        { 109u,    0, 1, 1 }, /* valid 0.00 C + CUSUM marker */
        { 112u,  100, 1, 0 },
        { 300u, 2380, 1, 0 }
    };
    memset(&snap, 0, sizeof(snap));
    snap.page = OWL_TEMP_PAGE;
    snap.now_s = 300u;
    snap.window_s = 300u;
    snap.temp_series.points = temp_pts;
    snap.temp_series.count = sizeof(temp_pts) / sizeof(temp_pts[0]);
    snap.temp_series.max_gap_s = 6u;
    snap.temp_valid = 1u;
    snap.temp_centi_c = 0; /* valid 0.00 C */
    snap.kalman.valid = 0u;

    assert(OwlRenderOledPage(f1, &snap) == 0);
    assert(OwlRenderOledPage(f2, &snap) == 0);
    assert(memcmp(f1, f2, sizeof(f1)) == 0); /* deterministic */
    /* Forecast zone (x=103..126, y=13..31 and 33..51; y=32 is mid grid dot) must be blank when kalman.valid==0 */
    assert(CountPixels(f1, 103, 13, 126, 31) == 0u);
    assert(CountPixels(f1, 103, 33, 126, 51) == 0u);
    /* Vertical now divider exists at x=102 */
    assert(CountPixels(f1, 102, 13, 102, 52) > 10u);

    /* Now enable Kalman forecast + 1-sigma funnel */
    snap.kalman.valid = 1u;
    snap.kalman.horizon_s = 60u;
    snap.kalman.est_centi_c = 2380;
    snap.kalman.pred_centi_c = 2520;
    snap.kalman.sigma_centi_c = 150;
    snap.kalman.trend = 1;
    assert(OwlRenderOledPage(f2, &snap) == 0);
    assert(memcmp(f1, f2, sizeof(f1)) != 0);
    assert(CountPixels(f2, 103, 13, 126, 51) > 10u);

    /* Need-calibration banner alters bottom bar */
    snap.need_calibration = 1u;
    assert(OwlRenderOledPage(f3, &snap) == 0);
    assert(memcmp(f2, f3, sizeof(f2)) != 0);
    snap.need_calibration = 0u;

    /* 3. RH page */
    static const OwlOledPoint rh_pts[] = {
        { 200u, 45, 1, 0 }, { 203u, 48, 1, 0 }, { 206u, 52, 1, 0 }
    };
    snap.page = OWL_RH_PAGE;
    snap.rh_valid = 1u;
    snap.rh_percent = 52;
    snap.rh_series.points = rh_pts;
    snap.rh_series.count = 3u;
    assert(OwlRenderOledPage(f1, &snap) == 0);
    assert(CountPixels(f1, 0, 0, 127, 63) > 50u);

    /* 4. LUX page */
    static const OwlOledPoint lux_pts[] = {
        { 200u, 85, 1, 0 }, { 203u, 102, 1, 0 }, { 206u, 260, 1, 0 }
    };
    snap.page = OWL_LUX_PAGE;
    snap.lux_valid = 1u;
    snap.lux = 260u;
    snap.lux_series.points = lux_pts;
    snap.lux_series.count = 3u;
    assert(OwlRenderOledPage(f2, &snap) == 0);
    assert(memcmp(f1, f2, sizeof(f1)) != 0);

    /* 5. DIAG page: LC vs HI mode produces distinct frames */
    snap.page = OWL_DIAG_PAGE;
    snap.diag.policy_name = "ADS2";
    snap.diag.hi_mode = 0u;
    snap.diag.busy_util_pm = 680u;
    snap.diag.completed_jobs = 1234u;
    snap.diag.miss_jobs = 0u;
    snap.diag.dht_ok = 42u;
    snap.diag.dht_err = 1u;
    snap.wifi_online = 1u;
    snap.uart_online = 1u;
    assert(OwlRenderOledPage(f1, &snap) == 0);
    snap.diag.hi_mode = 1u;
    assert(OwlRenderOledPage(f2, &snap) == 0);
    assert(memcmp(f1, f2, sizeof(f1)) != 0);

    puts("OLED 4-page renderer: OK");
    return 0;
}

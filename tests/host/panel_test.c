#include "panel.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static unsigned writes, fail_at;

static OwlPanel panel;
static OwlInputState keys;
static uint32_t ms;
static uint8_t ram[1024], frame[1024];
static OwlSsd1309 display;

static int Write(void *ctx, const uint8_t *p, size_t size)
{
    (void)ctx;
    static unsigned pos;
    if (++writes == fail_at) return -1;
    if (p[0] == 0 && size == 4) pos = (p[1] & 7u) * 128;
    if (p[0] == 0x40) {
        assert(size == 33 && pos + 32 <= sizeof(ram));
        memcpy(ram + pos, p+1, 32);
        pos += 32;
    }
    return 0;
}

static void Snapshot(FILE *out, uint32_t t)
{
    OwlPanelRender(&panel, t, frame);
    assert(OwlSsd1309Refresh(&display, frame) == 0);
    assert(memcmp(ram, frame, sizeof frame) == 0);
    assert(fwrite(ram, 1, sizeof ram, out) == sizeof ram);
}

static OwlInputAction Hold(unsigned mask, unsigned polls)
{
    OwlInputAction action = OWL_INPUT_NONE;
    for (unsigned i = 0; i < polls + 3; ++i) {
        OwlInputEvent e = OwlInputPoll(&keys, ms, true, i < polls ? mask : 0, false, false);
        if (e.action) {
            assert(!action);
            action = e.action;
            OwlPanelEvent(&panel, e);
        }
        ms += OWL_INPUT_POLL_MS;
    }
    return action;
}

static bool busy;
static bool View(void *ctx, OwlOledRequest v, bool calibration)
{
    if (busy) return false;
    OwlPanelEvent(ctx, (OwlInputEvent){.oled = v, .time_ms = ms,
                  .action = calibration ? OWL_NEED_CALIBRATION : OWL_OLED_REQUEST});
    return true;
}

static bool Layer(void *ctx, OwlMapLayer layer)
{
    if (busy) return false;
    OwlPanelEvent(ctx, (OwlInputEvent){.layer = layer, .time_ms = ms, .action = OWL_TFT_REQUEST});
    return true;
}

static void Backpressure(void)
{
    OwlInputDispatch d;
    OwlDispatchInit(&d);
    OwlInputPorts ports = {.ctx = &panel, .oled = View, .tft = Layer};
    busy = true;
    for (unsigned i = 0; i < 40; ++i, ms += 10) {
        unsigned mask = i >= 4 && i < 14 ? 1 : i >= 20 && i < 30 ? 2 : 0;
        OwlDispatchPoll(&d, &ports, ms, true, mask, (OwlScanSnapshot){0});
    }
    assert(d.tft_pending && d.oled_pending);
    busy = false;
    OwlDispatchPoll(&d, &ports, ms, true, 0, (OwlScanSnapshot){0});
    assert(!d.tft_pending && !d.oled_pending);
    assert(panel.layer == OWL_CONTOURS && panel.view.page == OWL_RH_PAGE);
    assert(OwlPanelNeedsRefresh(&panel, ms));
    panel.dirty = false;
    for (unsigned i = 0; i < 2000; i += 20) assert(!OwlPanelNeedsRefresh(&panel, ms+i));
    assert(OwlPanelNeedsRefresh(&panel, ms+2000));

    unsigned before = writes;
    assert(!OwlSsd1309Refresh(&display, frame) && writes == before);
    frame[7] ^= 1;
    fail_at = writes + 3;
    assert(OwlSsd1309Refresh(&display, frame) != 0);
    before = writes;
    assert(!OwlSsd1309Refresh(&display, frame) && writes == before + 5);
    assert(!memcmp(frame, ram, sizeof ram));
}

static void Slots(void)
{
    assert(OwlPanelInitSensor(&panel, 9));
    OwlSample t = {9,1,0,OWL_AIR_TEMP,-25,OWL_CENTI_C,0};
    OwlSample h = {9,1,0,OWL_HUMIDITY,55,OWL_PERCENT_RH,0};
    ++h.seq;
    assert(!OwlPanelFeed(&panel, t, h, 0));
    --h.seq;
    assert(OwlPanelFeed(&panel, t, h, 0) && panel.values[0] == -25);
    assert(!OwlPanelFeed(&panel, t, h, 0) && !panel.filter.missing_count);
    assert(!OwlPanelMissing(&panel, 3000, 2999));
    for (unsigned i = 1; i <= 10; ++i) {
        assert(OwlPanelMissing(&panel, i*3000, i*3000));
        assert(!OwlPanelMissing(&panel, i*3000, i*3000));
    }
    assert(panel.filter.disconnected && !panel.valid[0]);
    t.seq = h.seq = 12;
    t.t_mono_ms = h.t_mono_ms = 33000;
    t.value = 2500;
    h.value = 101;
    assert(!OwlPanelFeed(&panel, t, h, 40000));
    t.t_mono_ms = h.t_mono_ms = 42000;
    assert(OwlPanelFeed(&panel, t, h, 42000));
    assert(panel.valid[0] && !panel.valid[1] && !panel.filter.disconnected);
    assert(panel.values[0] == 2500 && !panel.valid[2]);
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    FILE *out = fopen(argv[1], "wb");
    assert(out && OwlPanelInit(&panel));
    assert(OwlSsd1309Init(&display, Write, NULL) == 0);
    OwlInputInit(&keys);
    for (unsigned i = 0; i <= 26; ++i) {
        ms = i * OWL_PERIOD_MS;
        OwlPanelSample(&panel, ms);
        assert(panel.air.accepted == (i != 18 && i != 21));
        assert(panel.air.change == (i == 10 ? OWL_RISE : i == 26 ? OWL_FALL : OWL_NO_CHANGE));
        if (i == 18) assert(panel.air.sample.flags & OWL_INVALID);
        if (i == 21) assert(panel.air.sample.flags & OWL_STALE);
        if (i == 10 || i == 18 || i == 21 || i == 26) Snapshot(out, ms);
    }
    Hold(0, 3);
    assert(Hold(1, 10) == OWL_OLED_REQUEST && panel.view.page == OWL_RH_PAGE);
    Snapshot(out, ms);
    assert(Hold(1, 10) == OWL_OLED_REQUEST && panel.view.page == OWL_LUX_PAGE);
    Snapshot(out, ms);
    assert(Hold(1, 87) == OWL_OLED_REQUEST && panel.view.window_seconds == 1800);
    assert(Hold(2, 10) == OWL_TFT_REQUEST && panel.layer == OWL_CONTOURS);
    Snapshot(out, ms);
    assert(Hold(2, 87) == OWL_NEED_CALIBRATION);
    Snapshot(out, ms);
    assert(Hold(3, 90) == OWL_HOME && panel.view.page == OWL_TEMP_PAGE);
    assert(panel.view.window_seconds == 300 && panel.layer == OWL_HEAT);
    for (unsigned i = 27; i < 30000; ++i) OwlPanelSample(&panel, i * OWL_PERIOD_MS);
    for (unsigned i = 0; i < 4; ++i) {
        assert(panel.plots[i].head < OWL_COLUMNS);
        for (unsigned j = 0; j < OWL_COLUMNS; ++j) assert(panel.plots[i].channel[1][j].low);
    }
    assert(!fclose(out));
    Backpressure();
    Slots();
    clock_t start = clock();
    for (unsigned i = 0; i < 5000; ++i) OwlPanelRender(&panel, i, frame);
    printf("Host render 5000 frames %.1f ms, idle writes=0, page retry=5 writes, queue retry OK\n",
           1000.0 * (clock() - start) / CLOCKS_PER_SEC);
    printf("OLED + F1/F2 + CUSUM: 30000 samples, 8 SSD1309 snapshots OK, state=%u bytes\n",
           (unsigned)sizeof panel);
}

#include <cstdio>
#include <cstring>
#include "tft_isotherm_demo.ino"

static uint8_t screen[480 * 320 * 2], expected[sizeof screen];
static unsigned pushes, attempts;

bool lgfx::LGFX_Device::init()
{
    assert(cs_high);
    return ++attempts > 1;
}

void lgfx::LGFX_Device::pushImage(int x, int y, int w, int h, const swap565_t *pixels)
{
    assert(x == 0 && w == 480 && h == 8 && y == int(pushes % 40) * 8);
    std::memcpy(screen + y * w * 2, pixels, w * h * 2);
    ++pushes;
}

static void Offer(uint32_t version, int16_t value)
{
    int16_t grid[OWL_FIELD_POINTS];
    for (auto &v : grid) v = value;
    uint8_t mask[OWL_MASK_BYTES];
    std::memset(mask, 255, sizeof mask);
    assert(OwlFieldSubmit(OwlDisplayInbox(), grid, OWL_FIELD_POINTS,
                          mask, sizeof mask, version, 0, 1000, 1, 2));
}

static void ExpectFrame(const OwlField &snapshot)
{
    assert(!OwlRenderIsothermRows(&snapshot, 0, 320, expected, sizeof expected));
    assert(!std::memcmp(screen, expected, sizeof screen));
    assert(pushes == yields);
}

int main()
{
    setup();
    assert(!display_ready && !pushes);
    loop();
    assert(display_ready && clock_ms == 2000 && !pushes);
    clock_ms = UINT32_MAX - 100;
    OwlField synthetic;
    OwlGenerateField(&synthetic, 0);
    for (int i = 0; i < 40; ++i) {
        if (i == 8) Offer(7, 2100);
        if (i == 20) Offer(8, 2900);
        loop();
        assert(pushes == unsigned(i + 1));
    }
    ExpectFrame(synthetic);
    OwlField latest = inbox.pending;
    for (unsigned i = 0; i < OWL_TFT_FRAME_INTERVAL_MS; ++i) loop();
    assert(pushes == 40);
    for (int i = 0; i < 40; ++i) loop();
    assert(pushes == 80 && field.version == 8 && !field.simulated);
    ExpectFrame(latest);
    clock_ms += 5000;
    loop();
    assert(pushes == 80 && phase == 1);
    /* Changing layer must redraw the last external frame, not wait for a new FIELD. */
    assert(!OwlDisplayLayer(5));
    assert(OwlDisplayLayer(OWL_TFT_HEAT));
    for (int i = 0; i < 40; ++i) {
        if (i == 10) assert(OwlDisplayLayer(OWL_TFT_CONF));
        if (i == 30) assert(OwlDisplayLayer(OWL_TFT_RISK));
        loop();
    }
    assert(!OwlRenderLayerRows(&latest, OWL_TFT_HEAT, 0, 320, expected, sizeof expected));
    assert(pushes == 120 && !std::memcmp(screen, expected, sizeof screen));
    clock_ms += OWL_TFT_FRAME_INTERVAL_MS;
    for (int i = 0; i < 40; ++i) loop();
    assert(!OwlRenderLayerRows(&latest, OWL_TFT_RISK, 0, 320, expected, sizeof expected));
    assert(pushes == 160 && yields == pushes && !std::memcmp(screen, expected, sizeof screen));
    assert(phase == 1 && field.version == 8);
    clock_ms += 5000;
    loop();
    assert(pushes == 160);
    std::puts("TFT loop: 160 tiles, frame-boundary layer changes, no mixing or SIM fallback");
}

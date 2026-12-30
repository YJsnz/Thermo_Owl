#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "tft_isotherms.h"
#include "input_task.h"

#ifdef OWL_WITH_FIELD
#include "thermal_field.h"
_Static_assert(OWL_FIELD_ROWS == OWL_TF_ROWS && OWL_FIELD_COLS == OWL_TF_COLS &&
               OWL_MASK_BYTES == OWL_TF_MASK_BYTES, "grid contract changed");
#endif

static OwlFieldInbox box;
static OwlField f;
static OwlMapCells cells;
static uint8_t frame[480*320*2], tile[OWL_TFT_TILE_BYTES];
static int16_t grid[OWL_FIELD_POINTS];
static uint8_t mask[OWL_MASK_BYTES];

static unsigned Pixel(unsigned x, unsigned y)
{
    unsigned i = (y * 480 + x) * 2;
    return (unsigned)frame[i] * 256 + frame[i+1];
}

static void Render(OwlTftLayer layer)
{
    assert(!OwlRenderLayerRows(&f, layer, 0, 320, frame, sizeof frame));
    for (unsigned y = 0; y < 320; y += 8) {
        assert(!OwlRenderLayerRows(&f, layer, y, 8, tile, sizeof tile));
        assert(!memcmp(tile, frame + y * 960, sizeof tile));
    }
}

static bool Submit(uint32_t version, unsigned w, unsigned h, const OwlMapCells *extra)
{
    return OwlFieldSubmitMap(&box, grid, OWL_FIELD_POINTS, mask, sizeof mask,
                             version, 10, 20, 36, 36, w, h, extra);
}

static void CheckMissingLayers(void)
{
    /* Version 3 has no arrays. Use its footer as the NO DATA reference. */
    static uint8_t missing[14 * OWL_TFT_WIDTH * 2];
    assert(!OwlRenderLayerRows(&f, OWL_TFT_DIFF, 301, 14, missing, sizeof missing));
    OwlMapCellsInit(&cells);
    assert(Submit(4, 1537, 811, &cells) && OwlFieldTake(&box, &f));
    for (int k = OWL_TFT_DIFF; k <= OWL_TFT_RISK; ++k) {
        Render((OwlTftLayer)k);
        assert(!memcmp(frame + 301 * 960, missing, sizeof missing));
    }
    /* Cell 0 is masked. Only one layer has a valid covered zero at a time. */
    for (int valid = OWL_TFT_DIFF; valid <= OWL_TFT_RISK; ++valid) {
        OwlMapCellsInit(&cells);
        cells.difference[0] = cells.confidence[0] = cells.risk[0] = 0;
        cells.difference[1] = valid == OWL_TFT_DIFF ? 0 : INT16_MIN;
        cells.confidence[1] = valid == OWL_TFT_CONF ? 0 : 101;
        cells.risk[1] = valid == OWL_TFT_RISK ? 0 : 3;
        assert(Submit(5 + valid - OWL_TFT_DIFF, 1537, 811, &cells) && OwlFieldTake(&box, &f));
        for (int k = OWL_TFT_DIFF; k <= OWL_TFT_RISK; ++k) {
            Render((OwlTftLayer)k);
            assert((memcmp(frame + 301 * 960, missing, sizeof missing) != 0) == (k == valid));
        }
    }
}

static void CheckKeys(void)
{
    OwlInputState keys;
    OwlInputInit(&keys);
    uint32_t now = 0;
    OwlInputEvent e = {0};
    for (int i = 0; i < 3; ++i, now += 10)
        OwlInputPoll(&keys, now, true, 0, false, false);
    const OwlTftLayer expected[] = {OWL_TFT_LINES, OWL_TFT_DIFF, OWL_TFT_CONF,
                                    OWL_TFT_RISK, OWL_TFT_HEAT};
    for (int k = 0; k < 5; ++k) {
        for (int i = 0; i < 9; ++i, now += 10)
            e = OwlInputPoll(&keys, now, true, i < 6 ? OWL_BUTTON_F2 : 0, false, false);
        assert(e.action == OWL_TFT_REQUEST && (unsigned)e.layer == (unsigned)expected[k]);
    }
}

#ifdef OWL_WITH_FIELD
static void Reconstruct(void)
{
    OwlFieldConfig cfg;
    OwlFieldConfigDefault(&cfg);
    OwlFieldSample samples[36];
    for (int i = 0; i < 36; ++i) {
        samples[i] = (OwlFieldSample){-500 + 200*(i%6), 300 + 200*(i/6),
            i == 15 ? 31 : 22, 0.04, 20000, 1000, 1};
    }
    OwlThermalGrid g;
    assert(!OwlFieldReconstruct(&cfg, samples, 36, 2000, &g));
    assert(g.covered_count == OWL_FIELD_POINTS && g.centi_c[8][18] == 3100);
    assert(OwlFieldSubmitMap(&box, &g.centi_c[0][0], OWL_TF_POINTS, g.valid,
          OWL_TF_MASK_BYTES, 8, g.first_ms, g.last_ms, 36, 36,
          (uint16_t)(cfg.x_max_mm - cfg.x_min_mm),
          (uint16_t)(cfg.y_far_mm - cfg.y_near_mm), NULL));
    assert(OwlFieldTake(&box, &f) && f.width_px == 240 && f.height_px == 240);
    Render(OWL_TFT_HEAT);
    assert(Pixel(224, 193) == OwlHeatColor(3100));
    assert(Pixel(224, 145) != OwlHeatColor(3100));
    Render(OWL_TFT_LINES);
    int lines = 0;
    for (int y = 155; y < 230; ++y)
        for (int x = 186; x < 262; ++x) lines += Pixel(x,y) == 0xffff;
    assert(lines > 0);
    assert(!OwlFieldReconstruct(&cfg, samples, 4, 2000, &g));
    assert(OwlFieldSubmitMap(&box, &g.centi_c[0][0], OWL_TF_POINTS, g.valid,
          OWL_TF_MASK_BYTES, 9, g.first_ms, g.last_ms, 4, 36, 1000, 1000, NULL));
    assert(OwlFieldTake(&box, &f));
    Render(OWL_TFT_LINES);
    assert(Pixel(318,51) == 0x4A8B || Pixel(318,51) == 0x2106);
    puts("Reconstructed 36 samples: (100,700) mm -> (224,193) px, sparse mask OK");
}
#endif

int main(void)
{
    CheckKeys();
    OwlMapCellsInit(&cells);
    memset(mask, 255, sizeof mask);
    mask[0] &= ~1u;
    for (int i = 0; i < OWL_FIELD_POINTS; ++i) grid[i] = 2000 + i%31 * 40;
    for (int i = 0; i < OWL_MAP_CELLS; ++i) {
        cells.difference[i] = (int16_t)(i%30 < 15 ? -400 : 400);
        cells.confidence[i] = i%30 < 15 ? 0 : 100;
        cells.risk[i] = (uint8_t)(i%30 / 10);
    }
    cells.risk[1] = 3;
    cells.confidence[1] = 101;
    cells.difference[1] = INT16_MIN;
    assert(Submit(1, 1000, 1000, &cells));
    assert(!Submit(2, 0, 1000, NULL) && !Submit(2, 1, 65535, NULL));
    OwlMapCellsInit(&cells);
    assert(OwlFieldTake(&box, &f) && f.version == 1 && f.width_px == 240);
    assert(!OwlRenderLayerRows(&f, OWL_TFT_HEAT, 0, 1, tile, sizeof tile));
    assert(OwlRenderLayerRows(&f, (OwlTftLayer)5, 0, 1, tile, sizeof tile) < 0);
    for (int k = 0; k <= OWL_TFT_RISK; ++k) {
        Render((OwlTftLayer)k);
        assert(Pixel(79, 145) == 0x10A3 && Pixel(320, 145) == 0x10A3);
        assert(Pixel(80, 285) == 0x4A8B || Pixel(80, 285) == 0x2106);
        if (k >= OWL_TFT_DIFF) {
            assert(Pixel(89, 285) == 0x4A8B || Pixel(89, 285) == 0x2106);
            assert(Pixel(95, 145) == Pixel(410, 289));
            assert(Pixel(310, 145) == Pixel(410, 50));
        }
        if (k == OWL_TFT_HEAT) assert(Pixel(160, 145) == OwlHeatColor(2400));
        if (k == OWL_TFT_LINES) assert(Pixel(160, 145) == 0xffff);
    }
    assert(Submit(2, 2000, 1000, NULL) && OwlFieldTake(&box, &f));
    assert(f.width_px == 360 && f.height_px == 180 && !f.has_cells);
    Render(OWL_TFT_RISK);
    assert(Pixel(95,145) == 0x4A8B || Pixel(95,145) == 0x2106);
    assert(Submit(3, 1537, 811, NULL) && OwlFieldTake(&box, &f));
    Render(OWL_TFT_LINES);
    CheckMissingLayers();
#ifdef OWL_WITH_FIELD
    Reconstruct();
#endif
    puts("TFT layers: F2 order, five tiled frames, aspect, invalid cells and version isolation OK");
}

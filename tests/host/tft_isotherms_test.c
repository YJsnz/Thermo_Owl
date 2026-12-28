#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "tft_isotherms.h"
#include "simulated_field.h"

static OwlSimulatedField a, b;
static uint8_t full[OWL_TFT_WIDTH * OWL_TFT_HEIGHT * 2], tile[OWL_TFT_TILE_BYTES];

int main(void)
{
    OwlGenerateField(&a, 0);
    OwlGenerateField(&b, 0);
    assert(memcmp(&a, &b, sizeof(a)) == 0);
    OwlGenerateField(&b, 9);
    assert(memcmp(&a, &b, sizeof(a)) != 0);
    for (int y = 0; y < OWL_FIELD_ROWS; ++y) {
        for (int x = 0; x < OWL_FIELD_COLS; ++x) {
            int t = a.centi_c[y][x];
            assert(t >= OWL_FIELD_MIN && t <= OWL_FIELD_MAX);
            assert(OwlFieldAt(&a, x * OWL_FIELD_CELL, y * OWL_FIELD_CELL) == t);
        }
    }
    for (int y = 0; y < OWL_FIELD_ROWS - 1; ++y)
        for (int x = 0; x < OWL_FIELD_COLS - 1; ++x) {
            int sum = a.centi_c[y][x] + a.centi_c[y][x + 1] +
                      a.centi_c[y + 1][x] + a.centi_c[y + 1][x + 1];
            assert(OwlFieldAt(&a, x * 12 + 6, y * 12 + 6) == sum / 4);
        }
    assert(OwlHeatColor(-100) == OwlHeatColor(OWL_FIELD_MIN));
    assert(OwlHeatColor(9999) == OwlHeatColor(OWL_FIELD_MAX));
    assert(OwlHeatColor(OWL_FIELD_MIN) != OwlHeatColor(OWL_FIELD_MAX));
    assert(OwlRenderIsothermRows(&a, 0, OWL_TFT_HEIGHT, full, sizeof(full)) == 0);
    for (unsigned int y = 0; y < OWL_TFT_HEIGHT; y += OWL_TFT_TILE_ROWS) {
        assert(OwlRenderIsothermRows(&a, y, OWL_TFT_TILE_ROWS, tile, sizeof(tile)) == 0);
        assert(memcmp(tile, full + y * OWL_TFT_WIDTH * 2, sizeof(tile)) == 0);
    }
    unsigned int white = 0;
    for (int y = 50; y < 290; ++y)
        for (int x = 20; x < 380; ++x) {
            size_t i = (size_t)(y * OWL_TFT_WIDTH + x) * 2;
            if (full[i] == 255 && full[i + 1] == 255) ++white;
        }
    assert(white > 0 && white < 360 * 240 / 4);
    assert(OwlRenderIsothermRows(NULL, 0, 1, tile, sizeof(tile)) != 0);
    assert(OwlRenderIsothermRows(&a, 319, 2, tile, sizeof(tile)) != 0);
    assert(OwlRenderIsothermRows(&a, 0, 1, tile, 1) != 0);
    puts("TFT isotherms: OK");
    return 0;
}

#include <stdio.h>
#include <string.h>
#include "tft_isotherms.h"
#include "simulated_field.h"

static OwlSimulatedField field;
static uint8_t tile[OWL_TFT_TILE_BYTES];

int main(int argc, char **argv)
{
    int layers = argc == 3 && strcmp(argv[2], "--layers") == 0;
    if (argc != 2 && !layers) return 1;
    FILE *file = fopen(argv[1], "wb");
    if (!file) return 1;
    OwlGenerateField(&field, 9);
    if (layers) {
        /* Synthetic legend fixtures, never a risk or confidence estimator. */
        field.width_px = field.height_px = 240;
        field.has_cells = true;
        for (int i = 0; i < OWL_MAP_CELLS; ++i) {
            int c = i % 30, r = i / 30;
            field.cells.difference[i] = (int16_t)(field.centi_c[r][c] - 2500);
            field.cells.confidence[i] = (uint8_t)(c * 100 / 29);
            field.cells.risk[i] = (uint8_t)((c + r) / 16);
        }
    }
    for (int k = 0; k < (layers ? 6 : 1); ++k) {
        if (k == 5) field.has_cells = false;
        OwlTftLayer layer = !layers ? OWL_TFT_LINES : k == 5 ? OWL_TFT_RISK : (OwlTftLayer)k;
        for (unsigned int y = 0; y < OWL_TFT_HEIGHT; y += OWL_TFT_TILE_ROWS) {
            if (OwlRenderLayerRows(&field, layer, y, OWL_TFT_TILE_ROWS, tile, sizeof(tile)) ||
                fwrite(tile, 1, sizeof(tile), file) != sizeof(tile)) {
                fclose(file);
                return 1;
            }
        }
    }
    return fclose(file) != 0;
}

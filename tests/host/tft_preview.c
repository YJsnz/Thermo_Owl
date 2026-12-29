#include <stdio.h>
#include "tft_isotherms.h"
#include "simulated_field.h"

static OwlSimulatedField field;
static uint8_t tile[OWL_TFT_TILE_BYTES];

int main(int argc, char **argv)
{
    if (argc != 2) return 1;
    FILE *file = fopen(argv[1], "wb");
    if (!file) return 1;
    OwlGenerateField(&field, 9);
    for (unsigned int y = 0; y < OWL_TFT_HEIGHT; y += OWL_TFT_TILE_ROWS) {
        if (OwlRenderIsothermRows(&field, y, OWL_TFT_TILE_ROWS, tile, sizeof(tile)) ||
            fwrite(tile, 1, sizeof(tile), file) != sizeof(tile)) {
            fclose(file);
            return 1;
        }
    }
    return fclose(file) != 0;
}

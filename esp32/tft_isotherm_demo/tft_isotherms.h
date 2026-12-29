#ifndef OWL_TFT_ISOTHERMS_H
#define OWL_TFT_ISOTHERMS_H

#include <stddef.h>
#include <stdint.h>
#include "field_grid.h"

#define OWL_TFT_WIDTH 480
#define OWL_TFT_HEIGHT 320
#define OWL_TFT_TILE_ROWS 8
#define OWL_TFT_TILE_BYTES (OWL_TFT_WIDTH * OWL_TFT_TILE_ROWS * 2)

#ifdef __cplusplus
extern "C" {
#endif

typedef struct { int x, y; } OwlVertex;
typedef struct { OwlVertex a, b; } OwlSegment;
/* TL, TR, BR, BL in centi-C. Coordinates are local to a 12 px cell. */
unsigned OwlContourSegments(const int16_t corner[4], int level, OwlSegment out[2]);

/* Pixels are RGB565, most significant byte first. Rows may be rendered in
 * any order. Returns zero on success and rejects invalid buffer bounds. */
int OwlRenderIsothermRows(const OwlField *field, unsigned int first,
                          unsigned int rows, uint8_t *out, size_t capacity);
uint16_t OwlHeatColor(int centi_c);

#ifdef __cplusplus
}
#endif

#endif

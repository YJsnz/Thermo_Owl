#ifndef OWL_TFT_ISOTHERMS_H
#define OWL_TFT_ISOTHERMS_H

#include <stddef.h>
#include <stdint.h>
#include "simulated_field.h"

#define OWL_TFT_WIDTH 480
#define OWL_TFT_HEIGHT 320
#define OWL_TFT_TILE_ROWS 8
#define OWL_TFT_TILE_BYTES (OWL_TFT_WIDTH * OWL_TFT_TILE_ROWS * 2)

#ifdef __cplusplus
extern "C" {
#endif

/* Pixels are RGB565, most significant byte first. Rows may be rendered in
 * any order. Returns zero on success and rejects invalid buffer bounds. */
int OwlRenderIsothermRows(const OwlSimulatedField *field, unsigned int first,
                          unsigned int rows, uint8_t *out, size_t capacity);
uint16_t OwlHeatColor(int centi_c);

#ifdef __cplusplus
}
#endif

#endif

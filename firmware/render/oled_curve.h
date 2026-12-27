#ifndef OWL_OLED_CURVE_H
#define OWL_OLED_CURVE_H

#include <stdint.h>
#include "temperature_history.h"

#define OWL_OLED_WIDTH 128
#define OWL_OLED_HEIGHT 64
#define OWL_OLED_BYTES 1024

/* SSD1309 page layout, one bit per pixel. The caller owns the frame. */
void OwlRenderSimulatedCurve(uint8_t frame[OWL_OLED_BYTES],
                            const OwlTemperatureHistory *history, uint32_t now);

#endif

#ifndef SIM_PANEL_H
#define SIM_PANEL_H

#include "oled_curve.h"
#include "ssd1309.h"
#include "cusum.h"

/* Reconstruct the actual SSD1309 data transactions, independently of its cache. */
typedef struct {
    uint8_t ram[OWL_OLED_BYTES];
    unsigned page, column, packets;
} SimBus;

int SimWrite(void *ctx, const uint8_t *data, size_t n);
void SimLabel(uint8_t *frame, unsigned x, const char *s);
void SimCurve(uint8_t *frame, const OwlTemperatureHistory *h, uint32_t seconds,
              OwlChange change, bool disconnected);

#endif

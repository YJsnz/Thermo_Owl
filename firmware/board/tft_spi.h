#ifndef OWL_TFT_SPI_H
#define OWL_TFT_SPI_H

#include "st7796s.h"

int OwlTftBusInit(void);
int OwlTftBusWrite(void *ctx, int data, const uint8_t *bytes, size_t length);
int OwlTftBusReset(void *ctx, int released);

#endif

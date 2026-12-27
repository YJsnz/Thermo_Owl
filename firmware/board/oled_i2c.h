#ifndef OWL_OLED_I2C_H
#define OWL_OLED_I2C_H

#include <stddef.h>
#include <stdint.h>

/* Four-pin I2C modules normally provide their own power-on reset. */
#ifndef OWL_OLED_ADDRESS
#define OWL_OLED_ADDRESS 0x3Cu
#endif
#ifndef OWL_OLED_EXTERNAL_RESET
#define OWL_OLED_EXTERNAL_RESET 0
#endif

int OwlOledBusInit(void);
int OwlOledResetLevel(int released);
int OwlOledBusWrite(void *context, const uint8_t *bytes, size_t length);

#endif

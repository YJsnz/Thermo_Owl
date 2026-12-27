#ifndef OWL_SSD1309_H
#define OWL_SSD1309_H

#include <stddef.h>
#include <stdint.h>

#define OWL_SSD1309_WIDTH 128u
#define OWL_SSD1309_PAGES 8u
#define OWL_SSD1309_BYTES (OWL_SSD1309_WIDTH * OWL_SSD1309_PAGES)

/* Return 0 on success. Each transfer includes the I2C control byte. */
typedef int (*OwlOledWrite)(void *context, const uint8_t *bytes, size_t length);
typedef struct {
    OwlOledWrite write;
    void *context;
    uint8_t previous[OWL_SSD1309_BYTES];
    uint8_t valid_pages;
} OwlSsd1309;

/* Hardware reset and its settling delay must precede initialization. */
int OwlSsd1309Init(OwlSsd1309 *display, OwlOledWrite write, void *context);
int OwlSsd1309Refresh(OwlSsd1309 *display, const uint8_t frame[OWL_SSD1309_BYTES]);

#endif

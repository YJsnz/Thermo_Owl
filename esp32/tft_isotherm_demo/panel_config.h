#ifndef OWL_ESP32_PANEL_CONFIG_H
#define OWL_ESP32_PANEL_CONFIG_H

/*
 * Verified ESP32 + ST7796S (480x320) LovyanGFX configuration
 * Arduino-ESP32 core: 4.0.0 (SPI3_HOST replaces legacy VSPI_HOST)
 */

#ifndef OWL_TFT_SPI_HOST
#define OWL_TFT_SPI_HOST SPI3_HOST
#endif

/* Lower to 27000000 or 20000000 if long jumper wires cause visual noise. */
#ifndef OWL_TFT_SPI_FREQ_WRITE
#define OWL_TFT_SPI_FREQ_WRITE 40000000
#endif

#ifndef OWL_TFT_SPI_FREQ_READ
#define OWL_TFT_SPI_FREQ_READ 16000000
#endif

#ifndef OWL_TFT_PIN_SCLK
#define OWL_TFT_PIN_SCLK 18
#endif
#ifndef OWL_TFT_PIN_MOSI
#define OWL_TFT_PIN_MOSI 23
#endif
#ifndef OWL_TFT_PIN_MISO
#define OWL_TFT_PIN_MISO 19
#endif
#ifndef OWL_TFT_PIN_DC
#define OWL_TFT_PIN_DC 16 /* LCD_RS */
#endif
#ifndef OWL_TFT_PIN_CS
#define OWL_TFT_PIN_CS 5 /* LCD_CS */
#endif
#ifndef OWL_TFT_PIN_RST
#define OWL_TFT_PIN_RST 17 /* LCD_RST */
#endif
#ifndef OWL_TFT_PIN_BUSY
#define OWL_TFT_PIN_BUSY -1
#endif

#ifndef OWL_TFT_PANEL_WIDTH
#define OWL_TFT_PANEL_WIDTH 320
#endif
#ifndef OWL_TFT_PANEL_HEIGHT
#define OWL_TFT_PANEL_HEIGHT 480
#endif
#ifndef OWL_TFT_ROTATION
#define OWL_TFT_ROTATION 1 /* Landscape 480x320 */
#endif

#ifndef OWL_TFT_INVERT
#define OWL_TFT_INVERT false
#endif
#ifndef OWL_TFT_RGB_ORDER
#define OWL_TFT_RGB_ORDER false
#endif

#ifndef OWL_TFT_FRAME_INTERVAL_MS
#define OWL_TFT_FRAME_INTERVAL_MS 200u
#endif

#endif

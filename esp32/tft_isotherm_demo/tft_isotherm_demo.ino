#include <Arduino.h>
#include <LovyanGFX.hpp>

#include "panel_config.h"
#include "simulated_field.h"
#include "tft_isotherms.h"

class OwlTft : public lgfx::LGFX_Device {
  lgfx::Panel_ST7796 _panel;
  lgfx::Bus_SPI _bus;

public:
  OwlTft(void) {
    {
      auto cfg = _bus.config();
      cfg.spi_host = OWL_TFT_SPI_HOST;
      cfg.spi_mode = 0;
      cfg.freq_write = OWL_TFT_SPI_FREQ_WRITE;
      cfg.freq_read = OWL_TFT_SPI_FREQ_READ;
      cfg.spi_3wire = false;
      cfg.use_lock = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk = OWL_TFT_PIN_SCLK;
      cfg.pin_mosi = OWL_TFT_PIN_MOSI;
      cfg.pin_miso = OWL_TFT_PIN_MISO;
      cfg.pin_dc = OWL_TFT_PIN_DC;
      _bus.config(cfg);
      _panel.setBus(&_bus);
    }
    {
      auto cfg = _panel.config();
      cfg.pin_cs = OWL_TFT_PIN_CS;
      cfg.pin_rst = OWL_TFT_PIN_RST;
      cfg.pin_busy = OWL_TFT_PIN_BUSY;
      cfg.panel_width = OWL_TFT_PANEL_WIDTH;
      cfg.panel_height = OWL_TFT_PANEL_HEIGHT;
      cfg.offset_x = 0;
      cfg.offset_y = 0;
      cfg.offset_rotation = 0;
      cfg.readable = false;
      cfg.invert = OWL_TFT_INVERT;
      cfg.rgb_order = OWL_TFT_RGB_ORDER;
      cfg.dlen_16bit = false;
      cfg.bus_shared = false;
      _panel.config(cfg);
    }
    setPanel(&_panel);
  }
};

static OwlTft tft;
static OwlSimulatedField field;
/* Big-endian RGB565 matches OwlRenderIsothermRows output and stays 2-byte aligned. */
static lgfx::swap565_t tile[OWL_TFT_WIDTH * OWL_TFT_TILE_ROWS];
static bool display_ready = false;
static uint32_t phase = 0;

static bool initDisplay() {
  pinMode(OWL_TFT_PIN_CS, OUTPUT);
  digitalWrite(OWL_TFT_PIN_CS, HIGH);
  if (!tft.init()) {
    Serial.println("[Thermo_Owl] TFT init failed, retrying");
    return false;
  }
  tft.setRotation(OWL_TFT_ROTATION);
  Serial.println("[Thermo_Owl] ESP32 TFT ST7796S simulation started (480x320, SPI3_HOST)");
  return true;
}

void setup() {
  Serial.begin(115200);
  /* No servo PWM channels are enabled in this display-only demo. */
  display_ready = initDisplay();
}

void loop() {
  if (!display_ready) {
    delay(2000);
    display_ready = initDisplay();
    return;
  }

  OwlGenerateField(&field, phase);
  bool ok = true;
  for (unsigned int y = 0; y < OWL_TFT_HEIGHT; y += OWL_TFT_TILE_ROWS) {
    if (OwlRenderIsothermRows(&field, y, OWL_TFT_TILE_ROWS,
                              reinterpret_cast<uint8_t *>(tile),
                              sizeof(tile)) != 0) {
      Serial.println("[Thermo_Owl] TFT tile render failed");
      ok = false;
      break;
    }
    tft.pushImage(0, static_cast<int32_t>(y), OWL_TFT_WIDTH, OWL_TFT_TILE_ROWS, tile);
    /* Yield between tiles to leave room for future UART receive and STOP handling. */
    yield();
  }

  if (ok) {
    ++phase;
  }
  delay(OWL_TFT_FRAME_INTERVAL_MS);
}

#include <Arduino.h>
#include <LovyanGFX.hpp>

#include "panel_config.h"
#if defined(OWL_DISPLAY_UART)
#include "display_wire.h"
#if !defined(OWL_DISPLAY_RX) || !defined(OWL_DISPLAY_TX) || !defined(OWL_DISPLAY_SESSION)
#error "Configure dedicated UART pins and a nonzero bench session first"
#endif
static_assert(OWL_DISPLAY_SESSION != 0, "zero session is reserved");
static_assert(OWL_DISPLAY_RX != OWL_DISPLAY_TX, "UART pins must differ");
static OwlWireLink link_rx = {};
static bool stale = false;

/* Read a bounded batch without waiting for a delimiter or a full packet. */
static void PollDisplayUart() {
  uint8_t buf[OWL_WIRE_MAX];
  size_t n = 0;
  while (n < sizeof buf && Serial2.available() > 0) {
    int v = Serial2.read();
    if (v < 0) break;
    buf[n++] = static_cast<uint8_t>(v);
  }
  OwlWireReceive(&link_rx, millis(), buf, n);
}
#endif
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
static OwlField field;
#if !defined(OWL_DISPLAY_UART)
static OwlFieldInbox inbox = {};
#endif
static bool external_source = false;
static unsigned int next_row = 0;
static uint32_t last_frame_ms = 0;
static bool started = false;
static OwlTftLayer requested = OWL_TFT_LINES, rendering = OWL_TFT_LINES;

/* Display task only. The current tile sequence keeps its original layer. */
bool OwlDisplayLayer(unsigned layer) {
  if (layer > OWL_TFT_RISK) return false;
  requested = static_cast<OwlTftLayer>(layer);
  return true;
}

/* Call on this loop's thread after validating and reassembling FIELD. */
OwlFieldInbox *OwlDisplayInbox() {
#if defined(OWL_DISPLAY_UART)
  return nullptr;  // UART owns the only inbox in this build.
#else
  return &inbox;
#endif
}
/* Big-endian RGB565 matches OwlRenderIsothermRows output and stays 2-byte aligned. */
static lgfx::swap565_t tile[OWL_TFT_WIDTH * OWL_TFT_TILE_ROWS];
static bool display_ready = false;
#if !defined(OWL_DISPLAY_UART)
static uint32_t phase = 0;
#endif

static bool initDisplay() {
  pinMode(OWL_TFT_PIN_CS, OUTPUT);
  digitalWrite(OWL_TFT_PIN_CS, HIGH);
  if (!tft.init()) {
    Serial.println("[Thermo_Owl] TFT init failed, retrying");
    return false;
  }
  tft.setRotation(OWL_TFT_ROTATION);
  Serial.println("[Thermo_Owl] ESP32 TFT ST7796S display started (480x320, SPI3_HOST)");
  return true;
}

void setup() {
  Serial.begin(115200);
#if defined(OWL_DISPLAY_UART)
  link_rx.session = OWL_DISPLAY_SESSION;
  Serial2.begin(115200, SERIAL_8N1, OWL_DISPLAY_RX, OWL_DISPLAY_TX);
#endif
  /* No servo PWM channels are enabled in this display-only demo. */
  display_ready = initDisplay();
}

void loop() {
#if defined(OWL_DISPLAY_UART)
  PollDisplayUart();
#endif
  if (!display_ready) {
    delay(2000);
    display_ready = initDisplay();
    return;
  }

  if (!next_row) {
    uint32_t now = millis();
    if (started && now - last_frame_ms < OWL_TFT_FRAME_INTERVAL_MS) {
      delay(1);
      return;
    }
#if defined(OWL_DISPLAY_UART)
    bool updated = OwlWireBeginFrame(&link_rx, &field);
    if (updated) {
      external_source = true;
      OwlDisplayLayer(link_rx.active.layer);
    }
    bool expired = now - link_rx.active_ms >= OWL_WIRE_STALE;
    if (!external_source || (!updated && requested == rendering && stale == expired)) {
      delay(1);
      return;
    }
    stale = expired;
#else
    if (OwlFieldTake(&inbox, &field)) external_source = true;
    else if (!external_source) OwlGenerateField(&field, phase++);
    else if (requested == rendering) {
      delay(1);
      return;
    }
#endif
    rendering = requested;
    started = true;
    last_frame_ms = now;
  }
  /* One synchronous tile per iteration, never swap the field mid-frame. */
  if (OwlRenderLayerRows(&field, rendering, next_row, OWL_TFT_TILE_ROWS,
                             reinterpret_cast<uint8_t *>(tile), sizeof(tile)) != 0) {
    Serial.println("[Thermo_Owl] TFT tile render failed");
    delay(10);
    return;
  }
#if defined(OWL_DISPLAY_UART)
  if (next_row == 16) {
    // Three status marks in the free header area. Red indicates a UI fault.
    uint8_t *pixels = reinterpret_cast<uint8_t *>(tile);
    for (unsigned i = 0; i < 3; ++i) {
      uint16_t color = stale ? 0xF800 : i != link_rx.active.page ? 0x2947 :
                       (link_rx.active.fault ? 0xF800 : 0x3ED9);
      for (unsigned y = 0; y < 6; ++y) {
        for (unsigned x = 0; x < 8; ++x) {
          unsigned at = 2 * (y * OWL_TFT_WIDTH + 310 + i * 12 + x);
          pixels[at] = color >> 8;
          pixels[at + 1] = color & 255;
        }
      }
    }
  }
#endif
  tft.pushImage(0, static_cast<int32_t>(next_row), OWL_TFT_WIDTH, OWL_TFT_TILE_ROWS, tile);
  next_row = (next_row + OWL_TFT_TILE_ROWS) % OWL_TFT_HEIGHT;
  yield();
}

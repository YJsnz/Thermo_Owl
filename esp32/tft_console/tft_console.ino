#include <Arduino.h>
#include <Wire.h>
#include <LovyanGFX.hpp>
#include <driver/gpio.h>

#include "panel_config.h"
#include "simulated_field.h"
#include "tft_isotherms.h"
#include "tft_console_state.h"

#define IR_SDA_PIN    21
#define IR_SCL_PIN    22
#define IR_I2C_ADDR   0x18
#define IR_REG_OBJ    0x02
#define UART2_RX_PIN  26
#define UART2_TX_PIN  27

#define MAP_X         0
#define MAP_Y         28
#define MAP_W         384
#define MAP_H         292
#define SIDE_X        384
#define SIDE_W        96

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
static OwlTftConsoleState console_st;
static OwlField field;
static OwlFieldInbox inbox = {};
static lgfx::swap565_t tile[OWL_TFT_WIDTH * OWL_TFT_TILE_ROWS];
static lgfx::swap565_t map_tile[OWL_CONSOLE_MAP_WIDTH * OWL_TFT_TILE_ROWS];
static bool display_ready = false;
static bool ui_dirty = true;
static uint32_t last_ir_ms = 0;
static uint32_t last_draw_ms = 0;
static uint32_t demo_phase = 0;
static char usb_buf[128];
static size_t usb_len = 0;
static bool usb_overflow = false;
static char u2_buf[128];
static size_t u2_len = 0;
static bool u2_overflow = false;

static bool readIrObjectTemp(int32_t *out_centi_c) {
  Wire.beginTransmission(IR_I2C_ADDR);
  Wire.write(IR_REG_OBJ);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((uint8_t)IR_I2C_ADDR, (uint8_t)2) != 2) return false;
  uint8_t hi = Wire.read();
  uint8_t lo = Wire.read();
  int16_t raw = (int16_t)(((uint16_t)hi << 8) | lo);
  *out_centi_c = (int32_t)raw * 10;
  return true;
}

static void drawTopBar() {
  char buf[48], ir_str[12];
  tft.fillRect(0, 0, OWL_TFT_WIDTH, 28, 0x1082);
  tft.drawFastHLine(0, 27, OWL_TFT_WIDTH, 0x4208);

  tft.setTextSize(2);
  tft.setTextColor(0x07FF, 0x1082);
  tft.setCursor(8, 6);
  if (console_st.mode == OWL_TFT_MODE_STANDBY) {
    tft.print("STANDBY");
  } else {
    tft.print(OwlTftConsoleLayerName(console_st.layer));
  }

  tft.setTextColor(console_st.calibrated ? 0x07E0 : 0xF800, 0x1082);
  tft.setCursor(116, 6);
  if (console_st.calibrated) {
    snprintf(buf, sizeof(buf), "CAL#%lu", (unsigned long)console_st.cal_id);
  } else {
    snprintf(buf, sizeof(buf), "UNCAL");
  }
  tft.print(buf);

  if (console_st.is_simulated && console_st.mode == OWL_TFT_MODE_HEATMAP) {
    tft.fillRoundRect(234, 4, 52, 20, 4, 0xFD20);
    tft.setTextColor(0x0000, 0xFD20);
    tft.setCursor(242, 6);
    tft.print("SIM");
  }

  OwlTftConsoleFormatCentiC(console_st.ir_centi_c, console_st.ir_valid, ir_str, sizeof(ir_str));
  tft.setTextColor(0xFFE0, 0x1082);
  snprintf(buf, sizeof(buf), "IR:%s", ir_str);
  tft.setCursor(320, 6);
  tft.print(buf);

  tft.fillCircle(464, 14, 6, console_st.uart_online ? 0x07E0 : 0xF800);
}

static void drawStandbyView() {
  char ir_str[16], air_str[16], line[64];
  tft.fillRect(0, MAP_Y, OWL_TFT_WIDTH, MAP_H, 0x0000);

  tft.setTextSize(2);
  tft.setTextColor(0x9CD3, 0x0000);
  tft.setCursor(120, 52);
  tft.print("LIVE IR SPOT TEMP");

  OwlTftConsoleFormatCentiC(console_st.ir_centi_c, console_st.ir_valid, ir_str, sizeof(ir_str));
  tft.setTextSize(5);
  tft.setTextColor(console_st.ir_valid ? 0xFFE0 : 0x8410, 0x0000);
  tft.setCursor(132, 86);
  tft.print(ir_str);

  tft.setTextSize(2);
  tft.setTextColor(0xFFFF, 0x0000);
  snprintf(line, sizeof(line), "PAN: %+d.%d   TILT: %+d.%d",
           console_st.pan_deci_deg / 10, abs(console_st.pan_deci_deg % 10),
           console_st.tilt_deci_deg / 10, abs(console_st.tilt_deci_deg % 10));
  tft.setCursor(76, 158);
  tft.print(line);

  tft.drawRoundRect(36, 194, 408, 52, 6, 0x4208);
  OwlTftConsoleFormatCentiC(console_st.air_centi_c, console_st.env_valid, air_str, sizeof(air_str));
  if (console_st.env_valid) {
    snprintf(line, sizeof(line), "AIR:%s  RH:%ld%%  LUX:%lu",
             air_str, (long)console_st.rh_percent, (unsigned long)console_st.lux);
  } else {
    snprintf(line, sizeof(line), "AIR:--.-C  RH:--%%  LUX:----");
  }
  tft.setTextColor(0x07FF, 0x0000);
  tft.setCursor(62, 212);
  tft.print(line);

  uint16_t bcol = console_st.scan_active ? 0x041F : (console_st.calibrated ? 0x03E0 : 0x8800);
  tft.fillRoundRect(36, 260, 408, 42, 6, bcol);
  tft.setTextColor(0xFFFF, bcol);
  tft.setCursor(66, 273);
  tft.print(OwlTftConsoleBanner(&console_st));
}

static void drawSidebar() {
  char buf[24], v[16];
  const char *legend = OwlTftConsoleLayerLegend(&console_st);
  tft.fillRect(SIDE_X, MAP_Y, SIDE_W, MAP_H, 0x1082);
  tft.drawFastVLine(SIDE_X, MAP_Y, MAP_H, 0x4208);

  if (strcmp(legend, "20-32C") == 0) {
    for (int i = 0; i < 96; ++i) {
      int c = 3200 - (i * 12);
      uint16_t col = OwlHeatColor(c);
      tft.drawFastHLine(SIDE_X + 12, MAP_Y + 14 + i, 20, col);
    }
    tft.setTextSize(1);
    tft.setTextColor(0xFFFF, 0x1082);
    tft.setCursor(SIDE_X + 38, MAP_Y + 12); tft.print("32C");
    tft.setCursor(SIDE_X + 38, MAP_Y + 58); tft.print("26C");
    tft.setCursor(SIDE_X + 38, MAP_Y + 102); tft.print("20C");
  } else {
    tft.setTextSize(1);
    tft.setTextColor(0xFD20, 0x1082);
    tft.setCursor(SIDE_X + 10, MAP_Y + 48);
    tft.print(legend);
  }

  tft.setTextSize(1);
  tft.setTextColor(0xFFFF, 0x1082);
  tft.setCursor(SIDE_X + 8, MAP_Y + 122);
  tft.print(console_st.is_simulated ? "MAX (SIM)" : "MAX");
  OwlTftConsoleFormatCentiC(console_st.max_centi_c, console_st.has_field, v, sizeof(v));
  tft.setCursor(SIDE_X + 8, MAP_Y + 136); tft.setTextColor(0xFBE0, 0x1082); tft.print(v);

  tft.setTextColor(0xFFFF, 0x1082);
  tft.setCursor(SIDE_X + 8, MAP_Y + 158);
  tft.print(console_st.is_simulated ? "MIN (SIM)" : "MIN");
  OwlTftConsoleFormatCentiC(console_st.min_centi_c, console_st.has_field, v, sizeof(v));
  tft.setCursor(SIDE_X + 8, MAP_Y + 172); tft.setTextColor(0x07FF, 0x1082); tft.print(v);

  tft.setTextColor(0xFFFF, 0x1082);
  tft.setCursor(SIDE_X + 8, MAP_Y + 194); tft.print("AIR");
  OwlTftConsoleFormatCentiC(console_st.air_centi_c, console_st.env_valid, v, sizeof(v));
  tft.setCursor(SIDE_X + 8, MAP_Y + 208); tft.setTextColor(0x07E0, 0x1082); tft.print(v);

  tft.setTextColor(0xFFFF, 0x1082);
  tft.setCursor(SIDE_X + 8, MAP_Y + 232);
  snprintf(buf, sizeof(buf), "COV %u%%", (unsigned)console_st.coverage_pct);
  tft.print(buf);
  tft.setCursor(SIDE_X + 8, MAP_Y + 248);
  snprintf(buf, sizeof(buf), "PRG %u%%", (unsigned)console_st.sample_progress_pct);
  tft.print(buf);
}

static void drawHeatmapView() {
  if (!console_st.has_field) {
    tft.fillRect(MAP_X, MAP_Y, MAP_W, MAP_H, 0x0000);
    tft.setTextSize(2);
    tft.setTextColor(0xFFE0, 0x0000);
    tft.setCursor(28, 150);
    tft.print("WAITING FOR LIVE SCAN DATA");
    drawSidebar();
    return;
  }
  OwlTftLayer layer = static_cast<OwlTftLayer>(console_st.layer);
  for (unsigned y = MAP_Y; y < OWL_TFT_HEIGHT; y += OWL_TFT_TILE_ROWS) {
    unsigned rows = OWL_TFT_TILE_ROWS;
    if (y + rows > OWL_TFT_HEIGHT) rows = OWL_TFT_HEIGHT - y;
    if (OwlRenderLayerRows(&field, layer, y, rows,
                           reinterpret_cast<uint8_t *>(tile), sizeof(tile)) == 0 &&
        OwlTftExtractMapTile(reinterpret_cast<const uint8_t *>(tile), rows,
                             reinterpret_cast<uint8_t *>(map_tile), sizeof(map_tile))) {
      tft.pushImage(MAP_X, y, OWL_CONSOLE_MAP_WIDTH, rows, map_tile);
    }
  }
  drawSidebar();
}

static void handleCommand(const char *cmd, bool from_uart2) {
  uint32_t seq = 0;
  OwlTftCmdAction act = OwlTftConsoleParseCommand(&console_st, cmd, millis(), from_uart2, &seq);
  if (act == OWL_CMD_PONG_REPLY) {
    char ir_str[16];
    if (console_st.ir_valid) {
      snprintf(ir_str, sizeof(ir_str), "%.1f", console_st.ir_centi_c / 100.0f);
    } else {
      snprintf(ir_str, sizeof(ir_str), "ERR");
    }
    Serial2.printf("PONG %lu IR=%s %s\n", (unsigned long)seq, ir_str,
                   console_st.ir_valid ? "OK" : "ERR");
    ui_dirty = true;
  } else if (act == OWL_CMD_RUN_DEMO) {
    OwlTftFieldStats fs;
    OwlGenerateField(&field, demo_phase++);
    if (OwlTftConsoleComputeFieldStats(&field, &fs)) {
      OwlTftConsoleApplyFieldStats(&console_st, &fs);
    }
    ui_dirty = true;
  } else if (act == OWL_CMD_REDRAW) {
    ui_dirty = true;
  }
}

static void pollSerial(Stream &s, char *buf, size_t *len, size_t cap,
                       bool *overflow, bool from_uart2) {
  while (s.available() > 0) {
    char c = (char)s.read();
    if (c == '\r') continue;
    if (c == '\n') {
      if (!*overflow && *len > 0) {
        buf[*len] = '\0';
        handleCommand(buf, from_uart2);
      }
      *len = 0;
      *overflow = false;
    } else if (*overflow) {
      continue;
    } else if (*len + 1 < cap) {
      buf[(*len)++] = c;
    } else {
      *overflow = true;
      *len = 0;
    }
  }
}

void setup() {
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, UART2_RX_PIN, UART2_TX_PIN);
  /* Critical: release internal pull-up on D26 so BearPi IO06 is not forced into JTAG mode. */
  gpio_set_pull_mode((gpio_num_t)UART2_RX_PIN, GPIO_FLOATING);

  Wire.begin(IR_SDA_PIN, IR_SCL_PIN);
  Wire.setClock(20000);

  pinMode(OWL_TFT_PIN_CS, OUTPUT);
  digitalWrite(OWL_TFT_PIN_CS, HIGH);

  OwlTftConsoleInit(&console_st);
  display_ready = tft.init();
  if (display_ready) {
    tft.setRotation(OWL_TFT_ROTATION);
    tft.fillScreen(0x0000);
  }
  Serial.println("[Thermo_Owl] ESP32 TFT Console ready (D26 FLOATING, IR D21/D22)");
}

void loop() {
  uint32_t now = millis();
  pollSerial(Serial, usb_buf, &usb_len, sizeof(usb_buf), &usb_overflow, false);
  pollSerial(Serial2, u2_buf, &u2_len, sizeof(u2_buf), &u2_overflow, true);
  OwlTftConsoleTick(&console_st, now);

  if (now - last_ir_ms >= 500u) {
    last_ir_ms = now;
    int32_t centi_c = 0;
    bool ok = readIrObjectTemp(&centi_c);
    OwlTftConsoleUpdateIr(&console_st, ok ? 1u : 0u, centi_c);
    ui_dirty = true;
  }

  if (display_ready && ui_dirty && (now - last_draw_ms >= 200u)) {
    last_draw_ms = now;
    ui_dirty = false;
    drawTopBar();
    if (console_st.mode == OWL_TFT_MODE_STANDBY) {
      drawStandbyView();
    } else {
      drawHeatmapView();
    }
  }
  delay(2);
}

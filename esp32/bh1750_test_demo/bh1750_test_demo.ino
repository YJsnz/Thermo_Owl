#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Wire.h>
#include <string.h>

#include "bh1750.h"
#include "bh1750_hal_config.h"
#include "panel_config.h"

/*
 * Thermo_Owl ESP32 BH1750 Bring-Up & ST7796S Live Lux Curve Demo
 * - Uses platform-independent firmware/drivers/bh1750.{h,c} via OwlBh1750Hal.
 * - Splits start and read so the I2C bus is released during the 180 ms conversion.
 * - Keeps TFT CS high on init and leaves servo pins (13/14) untouched.
 */

class OwlTft : public lgfx::LGFX_Device {
  lgfx::Panel_ST7796 _panel;
  lgfx::Bus_SPI _bus;

public:
  OwlTft() {
    auto bcfg = _bus.config();
    bcfg.spi_host = OWL_TFT_SPI_HOST;
    bcfg.spi_mode = 0;
    bcfg.freq_write = OWL_TFT_SPI_FREQ_WRITE;
    bcfg.freq_read = OWL_TFT_SPI_FREQ_READ;
    bcfg.pin_sclk = OWL_TFT_PIN_SCLK;
    bcfg.pin_mosi = OWL_TFT_PIN_MOSI;
    bcfg.pin_miso = OWL_TFT_PIN_MISO;
    bcfg.pin_dc = OWL_TFT_PIN_DC;
    _bus.config(bcfg);
    _panel.setBus(&_bus);

    auto pcfg = _panel.config();
    pcfg.pin_cs = OWL_TFT_PIN_CS;
    pcfg.pin_rst = OWL_TFT_PIN_RST;
    pcfg.pin_busy = OWL_TFT_PIN_BUSY;
    pcfg.panel_width = OWL_TFT_PANEL_WIDTH;
    pcfg.panel_height = OWL_TFT_PANEL_HEIGHT;
    pcfg.memory_width = OWL_TFT_PANEL_WIDTH;
    pcfg.memory_height = OWL_TFT_PANEL_HEIGHT;
    pcfg.offset_x = 0;
    pcfg.offset_y = 0;
    pcfg.invert = OWL_TFT_INVERT;
    pcfg.rgb_order = OWL_TFT_RGB_ORDER;
    _panel.config(pcfg);
    setPanel(&_panel);
  }
};

static OwlTft tft;
static bool tft_ok = false;

static int esp_i2c_write(void *, uint8_t addr7, const uint8_t *data, size_t len) {
  Wire.beginTransmission(addr7);
  size_t n = Wire.write(data, len);
  if (n != len) return -1;
  return Wire.endTransmission(true) == 0 ? 0 : -1;
}

static int esp_i2c_read(void *, uint8_t addr7, uint8_t *data, size_t len) {
  size_t got = Wire.requestFrom((int)addr7, (int)len, 1);
  if (got != len) return -1;
  for (size_t i = 0; i < len; ++i) {
    int v = Wire.read();
    if (v < 0) return -1;
    data[i] = (uint8_t)v;
  }
  return 0;
}

static uint8_t probe_bh1750() {
  const uint8_t cands[2] = {OWL_BH1750_ADDR_LOW, OWL_BH1750_ADDR_HIGH};
  for (int i = 0; i < 2; ++i) {
    Wire.beginTransmission(cands[i]);
    if (Wire.endTransmission(true) == 0) {
      return cands[i];
    }
  }
  return OWL_BH1750_ADDR_LOW;
}

static OwlBh1750 bh;
static uint8_t bh_addr = OWL_BH1750_ADDR_LOW;
static uint32_t next_start_ms = 0;
static uint32_t read_due_ms = 0;
static bool waiting_read = false;

static const int HIST_CAP = 60;
static int32_t hist_lux[HIST_CAP];
static bool hist_valid[HIST_CAP];
static int hist_count = 0;

static const char *status_label(OwlBh1750Status st, uint32_t flags) {
  if (st == OWL_BH1750_OK) return "NORMAL";
  if ((flags & OWL_STALE) != 0u) return "STALE";
  if ((flags & OWL_OCCLUDED) != 0u) return "OCCLUDED";
  if ((flags & OWL_SATURATED) != 0u) return "SATURATED";
  if (st == OWL_BH1750_IO_ERROR) return "IO_ERROR";
  return "BAD_DATA";
}

static void push_history(bool valid, int32_t lux) {
  if (hist_count < HIST_CAP) {
    hist_valid[hist_count] = valid;
    hist_lux[hist_count] = lux;
    hist_count++;
    return;
  }
  memmove(hist_valid, hist_valid + 1, (HIST_CAP - 1) * sizeof(hist_valid[0]));
  memmove(hist_lux, hist_lux + 1, (HIST_CAP - 1) * sizeof(hist_lux[0]));
  hist_valid[HIST_CAP - 1] = valid;
  hist_lux[HIST_CAP - 1] = lux;
}

static void draw_ui(OwlBh1750Status st, const OwlSample &s, const OwlBh1750Reading &r) {
  if (!tft_ok) return;

  const uint16_t BG = 0x0842;
  const uint16_t PANEL = 0x10A4;
  const uint16_t BORDER = 0x39E9;
  const uint16_t TEXT = 0xFFFF;
  const uint16_t MUTED = 0x9CD3;
  const uint16_t OK_COL = 0xFFE0; /* bright amber/yellow for light */
  const uint16_t ERR_COL = 0xF9A6;

  tft.fillRect(16, 52, 448, 96, PANEL);
  tft.drawRect(16, 52, 448, 96, BORDER);

  char buf[64];
  const char *st_txt = status_label(st, s.flags);

  tft.setTextSize(1);
  tft.setTextColor(MUTED, PANEL);
  tft.setCursor(32, 57);
  tft.print("ILLUMINANCE");
  tft.setCursor(250, 57);
  snprintf(buf, sizeof(buf), "ADDR 0x%02X", bh_addr);
  tft.print(buf);

  if (OwlSampleUsable(&s)) {
    tft.setTextColor(OK_COL, PANEL);
    tft.setTextSize(4);
    snprintf(buf, sizeof(buf), "%ld lx", (long)s.value);
    tft.setCursor(32, 74);
    tft.print(buf);
  } else {
    tft.setTextColor(ERR_COL, PANEL);
    tft.setTextSize(3);
    snprintf(buf, sizeof(buf), "%s", st_txt);
    tft.setCursor(32, 78);
    tft.print(buf);
  }

  tft.setTextSize(1);
  tft.setTextColor(MUTED, PANEL);
  snprintf(buf, sizeof(buf), "RAW: 0x%04X  STATE: %s", r.raw, st_txt);
  tft.setCursor(250, 82);
  tft.print(buf);

  snprintf(buf, sizeof(buf), "flags=0x%04lx", (unsigned long)s.flags);
  tft.setCursor(250, 100);
  tft.print(buf);

  snprintf(buf, sizeof(buf), "OK:%lu OCC:%lu SAT:%lu IO:%lu",
           (unsigned long)bh.stats.ok_count,
           (unsigned long)bh.stats.occluded_count,
           (unsigned long)bh.stats.saturated_count,
           (unsigned long)bh.stats.io_error_count);
  tft.setCursor(250, 120);
  tft.print(buf);

  const int cx = 16, cy = 164, cw = 448, ch = 136;
  tft.fillRect(cx, cy, cw, ch, BG);
  tft.drawRect(cx, cy, cw, ch, BORDER);

  int32_t v_min = 0, v_max = 0;
  bool any = false;
  for (int i = 0; i < hist_count; ++i) {
    if (!hist_valid[i]) continue;
    if (!any) {
      v_min = v_max = hist_lux[i];
      any = true;
    } else {
      if (hist_lux[i] < v_min) v_min = hist_lux[i];
      if (hist_lux[i] > v_max) v_max = hist_lux[i];
    }
  }
  if (!any) {
    tft.setTextColor(MUTED, BG);
    tft.setCursor(cx + 12, cy + 60);
    tft.print("Waiting for valid BH1750 samples...");
    return;
  }
  if (v_max - v_min < 20) {
    v_min = v_min > 10 ? v_min - 10 : 0;
    v_max = v_min + 20;
  }

  tft.setTextSize(1);
  tft.setTextColor(MUTED, BG);
  snprintf(buf, sizeof(buf), "%ld lx", (long)v_max);
  tft.setCursor(cx + 8, cy + 4);
  tft.print(buf);
  snprintf(buf, sizeof(buf), "%ld lx", (long)v_min);
  tft.setCursor(cx + 8, cy + ch - 12);
  tft.print(buf);

  bool have_prev = false;
  int px = 0, py = 0;
  for (int i = 0; i < hist_count; ++i) {
    if (!hist_valid[i]) {
      have_prev = false;
      continue;
    }
    int x = cx + 8 + (i * (cw - 16)) / (HIST_CAP - 1);
    int y = cy + ch - 12 - (int)(((int64_t)(hist_lux[i] - v_min) * (ch - 24)) / (v_max - v_min));
    if (have_prev) {
      tft.drawLine(px, py, x, y, OK_COL);
      tft.drawLine(px, py + 1, x, y + 1, OK_COL);
    }
    tft.fillCircle(x, y, 2, TEXT);
    px = x;
    py = y;
    have_prev = true;
  }
}

void setup() {
  Serial.begin(115200);
  delay(200);

#if OWL_BH1750_GND_PIN >= 0
  pinMode(OWL_BH1750_GND_PIN, OUTPUT);
  digitalWrite(OWL_BH1750_GND_PIN, LOW);
#endif
#if OWL_BH1750_VCC_PIN >= 0
  pinMode(OWL_BH1750_VCC_PIN, OUTPUT);
  digitalWrite(OWL_BH1750_VCC_PIN, HIGH);
#endif
  delay(50);

  Wire.begin(OWL_BH1750_SDA_PIN, OWL_BH1750_SCL_PIN, 100000u);
  bh_addr = probe_bh1750();
  Serial.printf("Thermo_Owl ESP32 BH1750 test ready (SDA=%d SCL=%d VCC=%d GND=%d addr=0x%02X)\n",
                OWL_BH1750_SDA_PIN, OWL_BH1750_SCL_PIN,
                OWL_BH1750_VCC_PIN, OWL_BH1750_GND_PIN, bh_addr);

  pinMode(OWL_TFT_PIN_CS, OUTPUT);
  digitalWrite(OWL_TFT_PIN_CS, HIGH);

  tft_ok = tft.init();
  if (tft_ok) {
    tft.setRotation(OWL_TFT_ROTATION);
    tft.fillScreen(0x0842);
    tft.setTextColor(0xFFFF, 0x0842);
    tft.setTextSize(2);
    tft.setCursor(16, 18);
    tft.print("Thermo_Owl | BH1750 (I2C)");
    tft.setTextSize(1);
    tft.setTextColor(0x9CD3, 0x0842);
    tft.setCursor(356, 24);
    tft.print("Portable C HAL");
  }

  OwlBh1750Hal hal = {esp_i2c_write, esp_i2c_read, nullptr};
  OwlBh1750Init(&bh, &hal, bh_addr, OWL_BH1750_ONE_TIME_HIGH_RES, (uint32_t)esp_random());
  next_start_ms = millis() + 200u;
}

void loop() {
  uint32_t now = millis();
  if (!waiting_read) {
    if ((int32_t)(now - next_start_ms) < 0) {
      delay(20);
      return;
    }
    OwlBh1750Status st = OwlBh1750Start(&bh, now, &read_due_ms);
    if (st == OWL_BH1750_OK) {
      waiting_read = true;
      return;
    }
    OwlSample bad;
    memset(&bad, 0, sizeof(bad));
    bad.seq = bh.seq++;
    bad.t_mono_ms = now;
    bad.flags = OWL_INVALID | OWL_IO_ERROR;
    OwlBh1750Reading br = {0u, 0, bad.flags};
    push_history(false, 0);
    draw_ui(st, bad, br);
    Serial.printf("BH1750 seq=%lu addr=0x%02X status=IO_ERROR stage=START flags=0x%lx io=%lu\n",
                  (unsigned long)bad.seq, bh_addr, (unsigned long)bad.flags,
                  (unsigned long)bh.stats.io_error_count);
    next_start_ms = now + OWL_BH1750_SAMPLE_PERIOD_MS;
    return;
  }

  if ((int32_t)(now - read_due_ms) < 0) {
    delay(10);
    return;
  }

  waiting_read = false;
  next_start_ms = now + (OWL_BH1750_SAMPLE_PERIOD_MS > bh.conv_ms
                             ? OWL_BH1750_SAMPLE_PERIOD_MS - bh.conv_ms
                             : 200u);

  OwlSample s;
  OwlBh1750Reading r;
  OwlBh1750Status st = OwlBh1750Read(&bh, now, &s, &r);
  if (st == OWL_BH1750_NOT_READY) {
    return;
  }
  bool usable = OwlSampleUsable(&s);
  push_history(usable, s.value);
  draw_ui(st, s, r);

  Serial.printf(
    "BH1750 seq=%lu t_ms=%lu addr=0x%02X status=%s lux=%ld raw=0x%04X flags=0x%lx ok=%lu occ=%lu sat=%lu io=%lu\n",
    (unsigned long)s.seq, (unsigned long)s.t_mono_ms, bh_addr,
    status_label(st, s.flags), (long)s.value, r.raw, (unsigned long)s.flags,
    (unsigned long)bh.stats.ok_count,
    (unsigned long)bh.stats.occluded_count,
    (unsigned long)bh.stats.saturated_count,
    (unsigned long)bh.stats.io_error_count);
}

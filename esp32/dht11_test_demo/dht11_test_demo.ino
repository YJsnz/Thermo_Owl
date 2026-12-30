#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <math.h>
#include <string.h>

#include "dht11.h"
#include "dht11_hal_config.h"
#include "panel_config.h"

/*
 * Thermo_Owl ESP32 DHT11 Bring-Up & ST7796S Live Curve Demo
 * - Uses platform-independent firmware/drivers/dht11.{h,c} via OwlDht11Hal.
 * - Keeps TFT CS high on init and leaves servo pins (13/14) untouched.
 * - Prints structured serial telemetry at 115200 8N1 even if TFT is disconnected.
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

static void esp_set_low(void *) {
  pinMode(OWL_DHT11_PIN, OUTPUT);
  digitalWrite(OWL_DHT11_PIN, LOW);
}

static void esp_set_pullup(void *) {
  pinMode(OWL_DHT11_PIN, INPUT_PULLUP);
}

static int esp_read_pin(void *) {
  return digitalRead(OWL_DHT11_PIN) ? 1 : 0;
}

static void esp_delay_ms(void *, uint32_t ms) {
  delay(ms);
}

static uint32_t esp_now_us(void *) {
  return (uint32_t)micros();
}

static OwlDht11 dht;
static uint32_t next_sample_ms = 0;

static const int HIST_CAP = 60;
static int32_t hist_t_centi[HIST_CAP];
static bool hist_valid[HIST_CAP];
static int hist_count = 0;

static float compute_dew_point_c(float temp_c, float rh_pct) {
  if (rh_pct < 1.0f) rh_pct = 1.0f;
  if (rh_pct > 100.0f) rh_pct = 100.0f;
  const float a = 17.625f;
  const float b = 243.04f;
  float alpha = logf(rh_pct / 100.0f) + (a * temp_c) / (b + temp_c);
  return (b * alpha) / (a - alpha);
}

static const char *status_name(OwlDht11Status st) {
  switch (st) {
    case OWL_DHT11_OK: return "OK";
    case OWL_DHT11_NOT_READY: return "NOT_READY";
    case OWL_DHT11_TIMEOUT: return "TIMEOUT";
    case OWL_DHT11_BAD_DATA: return "BAD_DATA";
    default: return "IO_ERROR";
  }
}

static void push_history(bool valid, int32_t temp_centi) {
  if (hist_count < HIST_CAP) {
    hist_valid[hist_count] = valid;
    hist_t_centi[hist_count] = temp_centi;
    hist_count++;
    return;
  }
  memmove(hist_valid, hist_valid + 1, (HIST_CAP - 1) * sizeof(hist_valid[0]));
  memmove(hist_t_centi, hist_t_centi + 1, (HIST_CAP - 1) * sizeof(hist_t_centi[0]));
  hist_valid[HIST_CAP - 1] = valid;
  hist_t_centi[HIST_CAP - 1] = temp_centi;
}

static void draw_ui(OwlDht11Status st, const OwlSample &ts, const OwlSample &rs,
                    const OwlDht11Reading &raw, float dew_c) {
  if (!tft_ok) return;

  const uint16_t BG = 0x0842;
  const uint16_t PANEL = 0x10A4;
  const uint16_t BORDER = 0x39E9;
  const uint16_t TEXT = 0xFFFF;
  const uint16_t MUTED = 0x9CD3;
  const uint16_t OK_COL = 0x2674;
  const uint16_t ERR_COL = 0xF9A6;
  const uint16_t ACCENT = 0x4C7F;

  tft.fillRect(16, 52, 448, 96, PANEL);
  tft.drawRect(16, 52, 448, 96, BORDER);

  char buf[64];
  if (OwlSampleUsable(&ts)) {
    tft.setTextSize(1);
    tft.setTextColor(MUTED, PANEL);
    tft.setCursor(32, 57);
    tft.print("AIR TEMP");
    tft.setCursor(220, 57);
    tft.print("HUMIDITY");

    tft.setTextColor(OK_COL, PANEL);
    tft.setTextSize(3);
    snprintf(buf, sizeof(buf), "%.1f C", ts.value / 100.0f);
    tft.setCursor(32, 72);
    tft.print(buf);

    tft.setTextColor(ACCENT, PANEL);
    snprintf(buf, sizeof(buf), "%ld %%", (long)rs.value);
    tft.setCursor(220, 72);
    tft.print(buf);

    tft.setTextColor(MUTED, PANEL);
    tft.setTextSize(2);
    snprintf(buf, sizeof(buf), "DEW %.1f C", dew_c);
    tft.setCursor(32, 114);
    tft.print(buf);
  } else {
    tft.setTextColor(ERR_COL, PANEL);
    tft.setTextSize(3);
    snprintf(buf, sizeof(buf), "ERR: %s", status_name(st));
    tft.setCursor(32, 76);
    tft.print(buf);
    tft.setTextSize(1);
    tft.setTextColor(MUTED, PANEL);
    snprintf(buf, sizeof(buf), "flags=0x%04lx (no fake zero)", (unsigned long)ts.flags);
    tft.setCursor(32, 120);
    tft.print(buf);
  }

  tft.setTextSize(1);
  tft.setTextColor(MUTED, PANEL);
  snprintf(buf, sizeof(buf), "RAW: %02X %02X %02X %02X %02X",
           raw.raw[0], raw.raw[1], raw.raw[2], raw.raw[3], raw.raw[4]);
  tft.setCursor(220, 112);
  tft.print(buf);

  snprintf(buf, sizeof(buf), "OK:%lu TO:%lu CK:%lu RG:%lu",
           (unsigned long)dht.stats.ok_count,
           (unsigned long)dht.stats.timeout_count,
           (unsigned long)dht.stats.checksum_count,
           (unsigned long)dht.stats.range_count);
  tft.setCursor(220, 128);
  tft.print(buf);

  /* Curve area (60 samples) */
  const int cx = 16, cy = 164, cw = 448, ch = 136;
  tft.fillRect(cx, cy, cw, ch, BG);
  tft.drawRect(cx, cy, cw, ch, BORDER);

  int32_t t_min = 0, t_max = 0;
  bool any = false;
  for (int i = 0; i < hist_count; ++i) {
    if (!hist_valid[i]) continue;
    if (!any) {
      t_min = t_max = hist_t_centi[i];
      any = true;
    } else {
      if (hist_t_centi[i] < t_min) t_min = hist_t_centi[i];
      if (hist_t_centi[i] > t_max) t_max = hist_t_centi[i];
    }
  }
  if (!any) {
    tft.setTextColor(MUTED, BG);
    tft.setCursor(cx + 12, cy + 60);
    tft.print("Waiting for valid DHT11 samples...");
    return;
  }
  if (t_max - t_min < 400) {
    int32_t mid = (t_min + t_max) / 2;
    t_min = mid - 200;
    t_max = mid + 200;
  }

  tft.setTextSize(1);
  tft.setTextColor(MUTED, BG);
  snprintf(buf, sizeof(buf), "%.1fC", t_max / 100.0f);
  tft.setCursor(cx + 8, cy + 4);
  tft.print(buf);
  snprintf(buf, sizeof(buf), "%.1fC", t_min / 100.0f);
  tft.setCursor(cx + 8, cy + ch - 12);
  tft.print(buf);

  bool have_prev = false;
  int px = 0, py = 0;
  for (int i = 0; i < hist_count; ++i) {
    if (!hist_valid[i]) {
      have_prev = false; /* leave gap on missing/invalid sample */
      continue;
    }
    int x = cx + 8 + (i * (cw - 16)) / (HIST_CAP - 1);
    int y = cy + ch - 12 - (int)(((int64_t)(hist_t_centi[i] - t_min) * (ch - 24)) / (t_max - t_min));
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
  Serial.printf("Thermo_Owl ESP32 DHT11 test ready (DATA=%d VCC=%d GND=%d, 3s period)\n",
                OWL_DHT11_PIN, OWL_DHT11_VCC_PIN, OWL_DHT11_GND_PIN);

  /* Optional GPIO power rail for bench DHT11 (<5mA) when hardware 3V3/GND pins are occupied. */
#if OWL_DHT11_GND_PIN >= 0
  pinMode(OWL_DHT11_GND_PIN, OUTPUT);
  digitalWrite(OWL_DHT11_GND_PIN, LOW);
#endif
#if OWL_DHT11_VCC_PIN >= 0
  pinMode(OWL_DHT11_VCC_PIN, OUTPUT);
  digitalWrite(OWL_DHT11_VCC_PIN, HIGH);
#endif

  /* Ensure TFT CS is high before bus init; never touch servo pins 13/14. */
  pinMode(OWL_TFT_PIN_CS, OUTPUT);
  digitalWrite(OWL_TFT_PIN_CS, HIGH);

  tft_ok = tft.init();
  if (tft_ok) {
    tft.setRotation(OWL_TFT_ROTATION);
    tft.fillScreen(0x0842);
    tft.setTextColor(0xFFFF, 0x0842);
    tft.setTextSize(2);
    tft.setCursor(16, 18);
    tft.print("Thermo_Owl | DHT11 (GPIO25)");
    tft.setTextSize(1);
    tft.setTextColor(0x9CD3, 0x0842);
    tft.setCursor(356, 24);
    tft.print("Portable C HAL");
  }

  OwlDht11Hal hal = {
    esp_set_low,
    esp_set_pullup,
    esp_read_pin,
    esp_delay_ms,
    esp_now_us,
    nullptr,
  };
  OwlDht11Init(&dht, &hal, (uint32_t)esp_random(), 2000u);
  next_sample_ms = millis() + 1000u; /* wait 1s after power-up per DHT11 spec */
}

void loop() {
  uint32_t now = millis();
  if ((int32_t)(now - next_sample_ms) < 0) {
    delay(20);
    return;
  }
  next_sample_ms = now + OWL_DHT11_SAMPLE_PERIOD_MS;

  OwlSample ts = {};
  OwlSample rs = {};
  OwlDht11Reading raw = {};
  OwlDht11Status st = OwlDht11Read(&dht, now, &ts, &rs, &raw);
  if (st == OWL_DHT11_NOT_READY) {
    return;
  }

  bool usable = OwlSampleUsable(&ts);
  float dew_c = usable ? compute_dew_point_c(ts.value / 100.0f, (float)rs.value) : 0.0f;
  push_history(usable, ts.value);
  draw_ui(st, ts, rs, raw, dew_c);

  if (usable) {
    Serial.printf(
      "DHT11 seq=%lu t_ms=%lu status=%s T=%.1fC RH=%ld%% dew=%.1fC raw=%02X,%02X,%02X,%02X,%02X flags=0x%lx ok=%lu to=%lu ck=%lu\n",
      (unsigned long)ts.seq, (unsigned long)ts.t_mono_ms, status_name(st),
      ts.value / 100.0f, (long)rs.value, dew_c,
      raw.raw[0], raw.raw[1], raw.raw[2], raw.raw[3], raw.raw[4],
      (unsigned long)ts.flags,
      (unsigned long)dht.stats.ok_count,
      (unsigned long)dht.stats.timeout_count,
      (unsigned long)dht.stats.checksum_count);
  } else {
    Serial.printf(
      "DHT11 seq=%lu t_ms=%lu status=%s flags=0x%lx raw=%02X,%02X,%02X,%02X,%02X ok=%lu to=%lu ck=%lu rg=%lu\n",
      (unsigned long)ts.seq, (unsigned long)ts.t_mono_ms, status_name(st),
      (unsigned long)ts.flags,
      raw.raw[0], raw.raw[1], raw.raw[2], raw.raw[3], raw.raw[4],
      (unsigned long)dht.stats.ok_count,
      (unsigned long)dht.stats.timeout_count,
      (unsigned long)dht.stats.checksum_count,
      (unsigned long)dht.stats.range_count);
  }
}

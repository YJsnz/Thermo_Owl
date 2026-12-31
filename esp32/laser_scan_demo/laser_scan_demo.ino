#include <Arduino.h>
#include <ESP32Servo.h>
#include <LovyanGFX.hpp>
#include <Wire.h>
#include <errno.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "bh1750.h"
#include "demo_guard.h"
#include "dht11.h"
#include "env_hal_config.h"
#include "gimbal_config.h"
#include "gimbal_controller.h"
#include "ground_scan.h"
#include "panel_config.h"
#include "square_smooth.h"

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

/* Layout (480x320 landscape) */
static constexpr int GRID_X = 18;
static constexpr int GRID_Y = 48;
static constexpr int GRID_W = 240;
static constexpr int GRID_H = 220;
static constexpr int PANEL_X = 276;
static constexpr int BAR_X = 18;
static constexpr int BAR_Y = 282;
static constexpr int BAR_W = 444;
static constexpr int BAR_H = 22;

static constexpr uint16_t COL_BG = 0x0861;      /* Dark slate */
static constexpr uint16_t COL_PANEL = 0x10A3;   /* Card background */
static constexpr uint16_t COL_BORDER = 0x4A69;  /* Grid line */
static constexpr uint16_t COL_PENDING = 0x2124; /* Unscanned cell */
static constexpr uint16_t COL_MOVING = 0xFD20;  /* Active target (amber) */
static constexpr uint16_t COL_DONE = 0x07E0;    /* Completed (green) */
static constexpr uint16_t COL_OOB = 0xB800;     /* Out-of-limits (red) */
static constexpr uint16_t COL_TEXT = 0xFFFF;
static constexpr uint16_t COL_MUTED = 0xAD55;

static OwlTft tft;
static Servo pan_servo;
static Servo tilt_servo;
static int16_t ir_obj_deci_c = 0;
static int16_t ir_amb_deci_c = 0;
static bool ir_obj_valid = false;
static bool ir_obj_err = false;
static uint32_t ir_obj_seq = 0u;
static uint32_t ir_obj_ts_ms = 0u;
static bool ir_amb_valid = false;
static uint32_t ir_amb_ts_ms = 0u;
static constexpr uint32_t IR_OBJ_STALE_MS = 3000u;
static constexpr uint32_t IR_AMB_STALE_MS = 12000u;
static int32_t ir_offset_pan_cdeg = -100;  /* default -1.00 deg from ruler measurement */
static int32_t ir_offset_tilt_cdeg = 30;   /* default +0.30 deg from ruler measurement */

static void irRecordObjSample(int16_t deci_c, uint32_t now_ms) {
#ifdef ARDUINO_ARCH_ESP32
  portENTER_CRITICAL(&env_mux);
#endif
  ir_obj_deci_c = deci_c;
  ir_obj_valid = true;
  ir_obj_err = false;
  ir_obj_seq++;
  ir_obj_ts_ms = now_ms;
#ifdef ARDUINO_ARCH_ESP32
  portEXIT_CRITICAL(&env_mux);
#endif
}

static void irRecordObjError() {
#ifdef ARDUINO_ARCH_ESP32
  portENTER_CRITICAL(&env_mux);
#endif
  ir_obj_valid = false;
  ir_obj_err = true;
#ifdef ARDUINO_ARCH_ESP32
  portEXIT_CRITICAL(&env_mux);
#endif
}

static void irRecordAmbSample(int16_t deci_c, uint32_t now_ms) {
#ifdef ARDUINO_ARCH_ESP32
  portENTER_CRITICAL(&env_mux);
#endif
  ir_amb_deci_c = deci_c;
  ir_amb_valid = true;
  ir_amb_ts_ms = now_ms;
#ifdef ARDUINO_ARCH_ESP32
  portEXIT_CRITICAL(&env_mux);
#endif
}

static void irRecordAmbError() {
#ifdef ARDUINO_ARCH_ESP32
  portENTER_CRITICAL(&env_mux);
#endif
  ir_amb_valid = false;
#ifdef ARDUINO_ARCH_ESP32
  portEXIT_CRITICAL(&env_mux);
#endif
}

static const int OWL_IR_SDA_PIN = 33;
static const int OWL_IR_SCL_PIN = 32;
static const uint8_t OWL_IR_ADDR = 0x18;

static bool irReadReg16LE(uint8_t reg, uint16_t *out) {
  Wire.beginTransmission(OWL_IR_ADDR);
  Wire.write(reg);
  if (Wire.endTransmission(false) != 0) {
    return false;
  }
  size_t got = Wire.requestFrom((int)OWL_IR_ADDR, 2, (int)true);
  if (got != 2 || Wire.available() < 2) {
    return false;
  }
  uint8_t lo = (uint8_t)Wire.read();
  uint8_t hi = (uint8_t)Wire.read();
  *out = (uint16_t)lo | ((uint16_t)hi << 8);
  return true;
}

static OwlGimbalController ctrl;
static OwlGroundGeom geom;
static OwlGroundScan scan;
static OwlSquareDemo sq;

typedef struct {
  int32_t temp_centi_c;
  int32_t rh_percent;
  int32_t lux;
  bool dht_valid;
  bool bh_valid;
  int last_dht_status;
  uint32_t revision;
} EnvHudState;

static EnvHudState env_state = { 0, 0, 0, false, false, 0, 0 };
static OwlDht11 dht_dev;
static OwlBh1750 bh_dev;
static char header_mode_label[12] = "READY";
#ifdef ARDUINO_ARCH_ESP32
static portMUX_TYPE env_mux = portMUX_INITIALIZER_UNLOCKED;
#endif

static bool tft_ready = false;
static bool servos_attached = false;
static uint16_t last_written_pan_us = 0;
static uint16_t last_written_tilt_us = 0;
#ifdef ARDUINO_ARCH_ESP32
static portMUX_TYPE ui_mux = portMUX_INITIALIZER_UNLOCKED;
static volatile uint32_t ui_sq_gen = 0;
static bool ui_task_started = false;
static volatile bool ui_need_stop_redraw = false;
static SemaphoreHandle_t tft_draw_mtx = nullptr;

static bool tftLock(TickType_t wait_ticks) {
  if (!tft_draw_mtx) return true;
  return xSemaphoreTake(tft_draw_mtx, wait_ticks) == pdTRUE;
}

static void tftUnlock() {
  if (tft_draw_mtx) {
    xSemaphoreGive(tft_draw_mtx);
  }
}
#endif
static OwlDemoMode demo_mode = OWL_DEMO_IDLE;
static bool dwelling = false;
static uint16_t scan_idx = 0;
static uint16_t done_count = 0;
static uint32_t dwell_start_ms = 0;
static uint32_t scan_id_counter = 1;
static uint32_t cmd_seq = 1;
static uint32_t last_loop_ms = 0;
/* External connection lifetime: an internally dispatched point is not a heartbeat. */
static uint32_t last_external_ping_ms = 0;
static uint8_t sq_ui_div = 0;
static int sq_last_px = -1;
static int sq_last_py = -1;
static uint8_t sq_prev_edge = 0xFF;
static uint32_t sq_last_tick_us = 0;
static uint32_t sq_ticks = 0;
static uint32_t sq_max_dt_us = 0;
static uint32_t sq_overruns = 0;
static int8_t pan_dir = -1;
static int8_t tilt_dir = -1;
static float sq_target_deg_s = 95.0f;
static bool sq_custom_valid = false;
static int32_t sq_custom_pan_cdeg[4] = {};
static int32_t sq_custom_tilt_cdeg[4] = {};
static OwlHomography sq_hom = {};
static char status_label[24] = "READY";
static char cmd_buf[256];
static size_t cmd_len = 0;
static bool cmd_overflow = false;
static bool cmd_bad_char = false;
static const int OWL_LOCAL_STOP_PIN = 0; /* Onboard BOOT button (active LOW) */
static const uint32_t OWL_DEMO_WATCHDOG_MS = 5000u;

static void applyOutputs() {
  if (ctrl.pwm_enabled) {
    if (!servos_attached) {
      pan_servo.setPeriodHertz(OWL_GIMBAL_PWM_HZ);
      tilt_servo.setPeriodHertz(OWL_GIMBAL_PWM_HZ);
      pan_servo.attach(OWL_GIMBAL_PIN_PAN, OWL_GIMBAL_HARD_MIN_US, OWL_GIMBAL_HARD_MAX_US);
      tilt_servo.attach(OWL_GIMBAL_PIN_TILT, OWL_GIMBAL_HARD_MIN_US, OWL_GIMBAL_HARD_MAX_US);
      servos_attached = true;
      last_written_pan_us = 0;
      last_written_tilt_us = 0;
    }
    if (ctrl.pan_us != last_written_pan_us) {
      pan_servo.writeMicroseconds(ctrl.pan_us);
      last_written_pan_us = ctrl.pan_us;
    }
    if (ctrl.tilt_us != last_written_tilt_us) {
      tilt_servo.writeMicroseconds(ctrl.tilt_us);
      last_written_tilt_us = ctrl.tilt_us;
    }
  } else {
#if !OWL_GIMBAL_SAFE_HOLD
    if (servos_attached) {
      pan_servo.detach();
      tilt_servo.detach();
      servos_attached = false;
      last_written_pan_us = 0;
      last_written_tilt_us = 0;
    }
#endif
  }
}

static uint16_t statusColor(OwlScanPointStatus st) {
  switch (st) {
    case OWL_SCAN_PT_MOVING: return COL_MOVING;
    case OWL_SCAN_PT_DONE: return COL_DONE;
    case OWL_SCAN_PT_OOB: return COL_OOB;
    default: return COL_PENDING;
  }
}

static void drawCellUnlocked(uint8_t r, uint8_t c, uint16_t color) {
  if (!tft_ready || geom.rows == 0 || geom.cols == 0) return;
  int cw = GRID_W / geom.cols;
  int ch = GRID_H / geom.rows;
  /* Row 0 (near) is drawn at bottom; far row at top. */
  int x = GRID_X + c * cw + 2;
  int y = GRID_Y + (geom.rows - 1 - r) * ch + 2;
  tft.fillRoundRect(x, y, cw - 4, ch - 4, 3, color);
}

static void drawCell(uint8_t r, uint8_t c, uint16_t color) {
#ifdef ARDUINO_ARCH_ESP32
  if (tftLock(pdMS_TO_TICKS(5))) {
    drawCellUnlocked(r, c, color);
    tftUnlock();
  }
#else
  drawCellUnlocked(r, c, color);
#endif
}

static void drawEnvHeaderBarUnlocked() {
  if (!tft_ready) return;
  EnvHudState snap = {};
#ifdef ARDUINO_ARCH_ESP32
  portENTER_CRITICAL(&env_mux);
  snap = env_state;
  portEXIT_CRITICAL(&env_mux);
#else
  snap = env_state;
#endif
  tft.fillRect(0, 0, 480, 44, COL_BG);
  tft.setTextSize(2);
  tft.setTextColor(COL_TEXT, COL_BG);
  tft.setCursor(18, 12);
  tft.print("THERMO_OWL");
  tft.setTextSize(1);
  tft.setTextColor(COL_MUTED, COL_BG);
  tft.setCursor(18, 30);
  tft.printf("%s", header_mode_label);

  /* Top right compact telemetry cards: Temp, RH, Lux */
  const int card_y = 8;
  const int card_h = 30;
  const int card_w = 92;
  const int gap = 6;
  const int start_x = 174;

  /* Temp card */
  tft.fillRoundRect(start_x, card_y, card_w, card_h, 4, COL_PANEL);
  tft.drawRoundRect(start_x, card_y, card_w, card_h, 4, COL_BORDER);
  tft.setTextSize(1);
  tft.setTextColor(COL_MUTED, COL_PANEL);
  tft.setCursor(start_x + 6, card_y + 4);
  tft.print("T");
  tft.setTextSize(2);
  tft.setTextColor(snap.dht_valid ? 0xFFE0 : COL_MUTED, COL_PANEL);
  tft.setCursor(start_x + 18, card_y + 8);
  if (snap.dht_valid) {
    tft.printf("%+.1fC", snap.temp_centi_c / 100.0f);
  } else {
    tft.print("--.-C");
  }

  /* RH card */
  int rh_x = start_x + card_w + gap;
  tft.fillRoundRect(rh_x, card_y, card_w, card_h, 4, COL_PANEL);
  tft.drawRoundRect(rh_x, card_y, card_w, card_h, 4, COL_BORDER);
  tft.setTextSize(1);
  tft.setTextColor(COL_MUTED, COL_PANEL);
  tft.setCursor(rh_x + 6, card_y + 4);
  tft.print("RH");
  tft.setTextSize(2);
  tft.setTextColor(snap.dht_valid ? 0x07FF : COL_MUTED, COL_PANEL);
  tft.setCursor(rh_x + 24, card_y + 8);
  if (snap.dht_valid) {
    tft.printf("%ld%%", (long)snap.rh_percent);
  } else {
    tft.print("--%");
  }

  /* Lux card */
  int lx_x = rh_x + card_w + gap;
  tft.fillRoundRect(lx_x, card_y, card_w, card_h, 4, COL_PANEL);
  tft.drawRoundRect(lx_x, card_y, card_w, card_h, 4, COL_BORDER);
  tft.setTextSize(1);
  tft.setTextColor(COL_MUTED, COL_PANEL);
  tft.setCursor(lx_x + 6, card_y + 4);
  tft.print("LX");
  tft.setTextSize(2);
  tft.setTextColor(snap.bh_valid ? COL_DONE : COL_MUTED, COL_PANEL);
  tft.setCursor(lx_x + 20, card_y + 8);
  if (snap.bh_valid) {
    tft.printf("%ldlx", (long)snap.lux);
  } else {
    tft.print("---lx");
  }
}

static void drawProgressBarUnlocked() {
  if (!tft_ready) return;
  uint16_t total = scan.reachable_count ? scan.reachable_count : 1;
  uint16_t done = done_count > scan.reachable_count ? scan.reachable_count : done_count;
  int fill_w = (int)((uint32_t)BAR_W * done / total);
  tft.drawRect(BAR_X, BAR_Y, BAR_W, BAR_H, COL_BORDER);
  if (fill_w > 2) tft.fillRect(BAR_X + 1, BAR_Y + 1, fill_w - 2, BAR_H - 2, COL_DONE);
  if (fill_w < BAR_W - 2) {
    tft.fillRect(BAR_X + 1 + fill_w, BAR_Y + 1, BAR_W - 2 - fill_w, BAR_H - 2, COL_PANEL);
  }
}

static void drawProgressBar() {
#ifdef ARDUINO_ARCH_ESP32
  if (tftLock(pdMS_TO_TICKS(5))) {
    drawProgressBarUnlocked();
    tftUnlock();
  }
#else
  drawProgressBarUnlocked();
#endif
}

static void drawInfoPanelUnlocked(const OwlScanPoint *active_pt) {
  if (!tft_ready) return;
  tft.fillRect(PANEL_X, GRID_Y, 186, GRID_H, COL_PANEL);
  tft.drawRect(PANEL_X, GRID_Y, 186, GRID_H, COL_BORDER);

  tft.setTextSize(2);
  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.setCursor(PANEL_X + 10, GRID_Y + 10);
  tft.printf("%s", status_label);

  uint16_t total = scan.reachable_count ? scan.reachable_count : 1;
  uint32_t pct = (uint32_t)done_count * 100u / total;
  tft.setCursor(PANEL_X + 10, GRID_Y + 40);
  tft.printf("%u/%u (%lu%%)", (unsigned)done_count, (unsigned)scan.reachable_count, (unsigned long)pct);

  tft.setTextSize(1);
  tft.setTextColor(COL_MUTED, COL_PANEL);
  tft.setCursor(PANEL_X + 10, GRID_Y + 72);
  tft.printf("OOB: %u   MODE: %s", (unsigned)scan.oob_count, scan.corners_only ? "CORNERS" : "GRID");

  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.setCursor(PANEL_X + 10, GRID_Y + 96);
  if (active_pt) {
    tft.printf("X: %ld cm  Y: %ld cm", (long)(active_pt->x_mm / 10), (long)(active_pt->y_mm / 10));
    tft.setCursor(PANEL_X + 10, GRID_Y + 114);
    tft.printf("PT: r=%u c=%u", (unsigned)active_pt->row, (unsigned)active_pt->col);
  } else {
    tft.print("X: -- cm   Y: -- cm");
    tft.setCursor(PANEL_X + 10, GRID_Y + 114);
    tft.print("PT: idle");
  }

  tft.setCursor(PANEL_X + 10, GRID_Y + 140);
  tft.printf("PAN : %+.1f deg (%u us)", ctrl.current_pan_cdeg / 100.0f, (unsigned)ctrl.pan_us);
  tft.setCursor(PANEL_X + 10, GRID_Y + 158);
  tft.printf("TILT: %+.1f deg (%u us)", ctrl.current_tilt_cdeg / 100.0f, (unsigned)ctrl.tilt_us);

  tft.setTextColor(COL_MUTED, COL_PANEL);
  tft.setCursor(PANEL_X + 10, GRID_Y + 184);
  tft.printf("H=%ldcm Y=%ld..%ldcm",
             (long)(geom.height_mm / 10),
             (long)(geom.y_near_mm / 10),
             (long)(geom.y_far_mm / 10));
  tft.setCursor(PANEL_X + 10, GRID_Y + 200);
  tft.printf("CAL=%u ARM=%u PWM=%u",
             (unsigned)ctrl.calibrated,
             (unsigned)ctrl.armed,
             (unsigned)ctrl.pwm_enabled);
}

static void drawInfoPanel(const OwlScanPoint *active_pt) {
#ifdef ARDUINO_ARCH_ESP32
  if (tftLock(pdMS_TO_TICKS(5))) {
    drawInfoPanelUnlocked(active_pt);
    tftUnlock();
  }
#else
  drawInfoPanelUnlocked(active_pt);
#endif
}

static void drawFullUI() {
  if (!tft_ready) return;
#ifdef ARDUINO_ARCH_ESP32
  if (!tftLock(pdMS_TO_TICKS(100))) return;
#endif
  tft.fillScreen(COL_BG);
  strncpy(header_mode_label, "GRID SCAN", sizeof(header_mode_label) - 1);
  header_mode_label[sizeof(header_mode_label) - 1] = '\0';
  drawEnvHeaderBarUnlocked();

  tft.drawRect(GRID_X - 1, GRID_Y - 1, GRID_W + 2, GRID_H + 2, COL_BORDER);
  for (uint8_t r = 0; r < geom.rows; ++r) {
    for (uint8_t c = 0; c < geom.cols; ++c) {
      drawCellUnlocked(r, c, COL_PENDING);
    }
  }
  for (uint16_t i = 0; i < scan.count; ++i) {
    drawCellUnlocked(scan.points[i].row, scan.points[i].col, statusColor(scan.points[i].status));
  }
  drawInfoPanelUnlocked(nullptr);
  drawProgressBarUnlocked();
#ifdef ARDUINO_ARCH_ESP32
  tftUnlock();
#endif
}

static void sqMapXYWithBounds(int32_t x_mm, int32_t y_mm,
                              int32_t x_half_mm, int32_t y_near_mm, int32_t y_far_mm,
                              int *ox, int *oy) {
  int pad = 28;
  int iw = GRID_W - 2 * pad;
  int ih = GRID_H - 2 * pad;
  float x_span = (float)(2 * (x_half_mm > 0 ? x_half_mm : 1));
  float y_span = (float)((y_far_mm > y_near_mm) ? (y_far_mm - y_near_mm) : 1);
  float fx = (float)(x_mm + x_half_mm) / x_span;
  float fy = (float)(y_mm - y_near_mm) / y_span;
  if (fx < 0.0f) fx = 0.0f; if (fx > 1.0f) fx = 1.0f;
  if (fy < 0.0f) fy = 0.0f; if (fy > 1.0f) fy = 1.0f;
  *ox = GRID_X + pad + (int)lroundf(fx * (float)iw);
  *oy = GRID_Y + GRID_H - pad - (int)lroundf(fy * (float)ih);
}

static void drawSquareFullUISnap(int32_t x_half_mm, int32_t y_near_mm, int32_t y_far_mm) {
  if (!tft_ready) return;
  tft.fillScreen(COL_BG);
  strncpy(header_mode_label, "SMOOTH SQ", sizeof(header_mode_label) - 1);
  header_mode_label[sizeof(header_mode_label) - 1] = '\0';
  drawEnvHeaderBarUnlocked();

  tft.fillRect(GRID_X, GRID_Y, GRID_W, GRID_H, COL_PANEL);
  tft.drawRect(GRID_X - 1, GRID_Y - 1, GRID_W + 2, GRID_H + 2, COL_BORDER);

  int x0, y0, x1, y1;
  sqMapXYWithBounds(-x_half_mm, y_near_mm, x_half_mm, y_near_mm, y_far_mm, &x0, &y0);
  sqMapXYWithBounds(x_half_mm, y_far_mm, x_half_mm, y_near_mm, y_far_mm, &x1, &y1);
  tft.drawRect(x0, y1, x1 - x0, y0 - y1, COL_PENDING);

  /* Corner markers and center crosshair */
  tft.fillCircle(x0, y0, 4, COL_MUTED);
  tft.fillCircle(x1, y0, 4, COL_MUTED);
  tft.fillCircle(x1, y1, 4, COL_MUTED);
  tft.fillCircle(x0, y1, 4, COL_MUTED);
  int cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;
  tft.drawFastHLine(cx - 6, cy, 13, COL_MUTED);
  tft.drawFastVLine(cx, cy - 6, 13, COL_MUTED);

  sq_last_px = -1;
  sq_last_py = -1;
}

static void drawSquareFullUI() {
  drawSquareFullUISnap(geom.x_half_mm, geom.y_near_mm, geom.y_far_mm);
}

static void drawSquareCardSnap(int32_t cur_x_mm, int32_t cur_y_mm,
                               int32_t cur_pan_cdeg, int32_t cur_tilt_cdeg,
                               uint16_t out_pan_us, uint16_t out_tilt_us,
                               int phase_val, uint8_t cur_lap,
                               uint8_t total_laps, uint8_t cur_edge,
                               float target_deg_s) {
  if (!tft_ready) return;
  tft.fillRect(PANEL_X, GRID_Y, 186, GRID_H, COL_PANEL);
  tft.drawRect(PANEL_X, GRID_Y, 186, GRID_H, COL_BORDER);
  tft.setTextSize(2);
  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.setCursor(PANEL_X + 10, GRID_Y + 10);
  tft.print(phase_val == OWL_SQ_DONE ? "SQ DONE" : "SQUARE");

  tft.setCursor(PANEL_X + 10, GRID_Y + 40);
  tft.printf("LAP %u/%u E%u", (unsigned)(cur_lap + 1u), (unsigned)total_laps, (unsigned)(cur_edge + 1u));

  tft.setTextSize(1);
  tft.setTextColor(COL_MUTED, COL_PANEL);
  tft.setCursor(PANEL_X + 10, GRID_Y + 72);
  const char *pname = "IDLE";
  switch (phase_val) {
    case OWL_SQ_APPROACH: pname = "APPROACH"; break;
    case OWL_SQ_EDGE: pname = "DRAW EDGE"; break;
    case OWL_SQ_DWELL: pname = "CORNER HOLD"; break;
    case OWL_SQ_RETURN_CENTER: pname = "CENTER"; break;
    case OWL_SQ_DONE: pname = "DONE"; break;
    default: break;
  }
  tft.printf("PHASE: %s", pname);

  tft.setTextColor(COL_TEXT, COL_PANEL);
  tft.setCursor(PANEL_X + 10, GRID_Y + 98);
  tft.printf("X: %ld cm  Y: %ld cm", (long)(cur_x_mm / 10), (long)(cur_y_mm / 10));
  tft.setCursor(PANEL_X + 10, GRID_Y + 124);
  tft.printf("PAN : %+.1f deg (%u us)", cur_pan_cdeg / 100.0f, (unsigned)out_pan_us);
  tft.setCursor(PANEL_X + 10, GRID_Y + 142);
  tft.printf("TILT: %+.1f deg (%u us)", cur_tilt_cdeg / 100.0f, (unsigned)out_tilt_us);

  tft.setTextColor(COL_MUTED, COL_PANEL);
  tft.setCursor(PANEL_X + 10, GRID_Y + 172);
  tft.printf("TRAP %.0fdeg/s", (double)target_deg_s);
  tft.setCursor(PANEL_X + 10, GRID_Y + 188);
  tft.print("CORE0 UI / CORE1 50Hz");

  /* Bottom progress bar based on lap + edge */
  uint32_t total_edges = (uint32_t)total_laps * 4u;
  uint32_t done_edges = (uint32_t)cur_lap * 4u + cur_edge + (phase_val == OWL_SQ_DONE ? 1u : 0u);
  if (done_edges > total_edges) done_edges = total_edges;
  int fill_w = (int)((uint32_t)BAR_W * done_edges / (total_edges ? total_edges : 1u));
  tft.drawRect(BAR_X, BAR_Y, BAR_W, BAR_H, COL_BORDER);
  if (fill_w > 2) tft.fillRect(BAR_X + 1, BAR_Y + 1, fill_w - 2, BAR_H - 2, COL_DONE);
  if (fill_w < BAR_W - 2) tft.fillRect(BAR_X + 1 + fill_w, BAR_Y + 1, BAR_W - 2 - fill_w, BAR_H - 2, COL_PANEL);
}

static void drawSquareTrailOnlyWithBounds(int32_t cur_x_mm, int32_t cur_y_mm,
                                          int32_t x_half_mm, int32_t y_near_mm, int32_t y_far_mm,
                                          int phase_val) {
  if (!tft_ready) return;
  int px, py;
  sqMapXYWithBounds(cur_x_mm, cur_y_mm, x_half_mm, y_near_mm, y_far_mm, &px, &py);
  if (sq_last_px >= 0 && (phase_val == OWL_SQ_EDGE || phase_val == OWL_SQ_DWELL)) {
    tft.drawLine(sq_last_px, sq_last_py, px, py, COL_DONE);
    tft.drawLine(sq_last_px + 1, sq_last_py, px + 1, py, COL_DONE);
  }
  if (sq_last_px >= 0 && (sq_last_px != px || sq_last_py != py)) {
    tft.fillCircle(sq_last_px, sq_last_py, 3, phase_val == OWL_SQ_EDGE ? COL_DONE : COL_PANEL);
  }
  tft.fillCircle(px, py, 4, COL_MOVING);
  sq_last_px = px;
  sq_last_py = py;
}

static void drawSquareFrame() {
  drawSquareTrailOnlyWithBounds(sq.cur_x_mm, sq.cur_y_mm,
                                geom.x_half_mm, geom.y_near_mm, geom.y_far_mm,
                                (int)sq.phase);
  drawSquareCardSnap(sq.cur_x_mm, sq.cur_y_mm, sq.cur_pan_cdeg, sq.cur_tilt_cdeg,
                     sq.out_pan_us, sq.out_tilt_us, (int)sq.phase,
                     sq.cur_lap, sq.total_laps, sq.cur_edge, sq.cfg.target_deg_s);
}

#ifdef ARDUINO_ARCH_ESP32
typedef struct {
  uint32_t gen;
  int32_t x_half_mm;
  int32_t y_near_mm;
  int32_t y_far_mm;
  int32_t cur_x_mm;
  int32_t cur_y_mm;
  int32_t cur_pan_cdeg;
  int32_t cur_tilt_cdeg;
  uint16_t out_pan_us;
  uint16_t out_tilt_us;
  float target_deg_s;
  OwlSquarePhase phase;
  uint8_t cur_lap;
  uint8_t total_laps;
  uint8_t cur_edge;
  uint8_t need_full_init;
  uint8_t dirty_trail;
  uint8_t dirty_card;
} UiSquareSnap;

static UiSquareSnap ui_sq_snap = {};

static void publishSquareSnap(bool full_init, bool dirty_trail, bool dirty_card) {
  portENTER_CRITICAL(&ui_mux);
  ui_sq_snap.gen = ui_sq_gen;
  ui_sq_snap.x_half_mm = geom.x_half_mm;
  ui_sq_snap.y_near_mm = geom.y_near_mm;
  ui_sq_snap.y_far_mm = geom.y_far_mm;
  ui_sq_snap.cur_x_mm = sq.cur_x_mm;
  ui_sq_snap.cur_y_mm = sq.cur_y_mm;
  ui_sq_snap.cur_pan_cdeg = sq.cur_pan_cdeg;
  ui_sq_snap.cur_tilt_cdeg = sq.cur_tilt_cdeg;
  ui_sq_snap.out_pan_us = sq.out_pan_us;
  ui_sq_snap.out_tilt_us = sq.out_tilt_us;
  ui_sq_snap.target_deg_s = sq.cfg.target_deg_s;
  ui_sq_snap.phase = sq.phase;
  ui_sq_snap.cur_lap = sq.cur_lap;
  ui_sq_snap.total_laps = sq.total_laps;
  ui_sq_snap.cur_edge = sq.cur_edge;
  if (full_init) {
    ui_sq_snap.need_full_init = 1u;
    ui_need_stop_redraw = false;
  }
  if (dirty_trail) ui_sq_snap.dirty_trail = 1u;
  if (dirty_card) ui_sq_snap.dirty_card = 1u;
  portEXIT_CRITICAL(&ui_mux);
}

static void invalidateSquareSnap() {
  portENTER_CRITICAL(&ui_mux);
  ui_sq_gen++;
  ui_sq_snap.need_full_init = 0u;
  ui_sq_snap.dirty_trail = 0u;
  ui_sq_snap.dirty_card = 0u;
  portEXIT_CRITICAL(&ui_mux);
}

static void tftSquareTask(void *) {
  for (;;) {
    UiSquareSnap local = {};
    uint32_t cur_gen = 0;
    portENTER_CRITICAL(&ui_mux);
    local = ui_sq_snap;
    cur_gen = ui_sq_gen;
    ui_sq_snap.need_full_init = 0u;
    ui_sq_snap.dirty_trail = 0u;
    ui_sq_snap.dirty_card = 0u;
    portEXIT_CRITICAL(&ui_mux);

    if (local.gen == cur_gen &&
        (local.need_full_init || local.dirty_trail || local.dirty_card)) {
      if (tftLock(pdMS_TO_TICKS(50))) {
        portENTER_CRITICAL(&ui_mux);
        bool still_valid = (local.gen == ui_sq_gen);
        portEXIT_CRITICAL(&ui_mux);
        if (still_valid) {
          if (local.need_full_init) {
            drawSquareFullUISnap(local.x_half_mm, local.y_near_mm, local.y_far_mm);
          }
          if (local.dirty_trail) {
            drawSquareTrailOnlyWithBounds(local.cur_x_mm, local.cur_y_mm,
                                          local.x_half_mm, local.y_near_mm, local.y_far_mm,
                                          (int)local.phase);
          }
          if (local.dirty_card) {
            drawSquareCardSnap(local.cur_x_mm, local.cur_y_mm,
                               local.cur_pan_cdeg, local.cur_tilt_cdeg,
                               local.out_pan_us, local.out_tilt_us,
                               (int)local.phase, local.cur_lap,
                               local.total_laps, local.cur_edge,
                               local.target_deg_s);
          }
        }
        tftUnlock();
      }
    }
    bool need_stop = false;
    portENTER_CRITICAL(&ui_mux);
    need_stop = ui_need_stop_redraw;
    portEXIT_CRITICAL(&ui_mux);
    if (need_stop) {
      if (tftLock(portMAX_DELAY)) {
        portENTER_CRITICAL(&ui_mux);
        bool still_need = ui_need_stop_redraw;
        ui_need_stop_redraw = false;
        portEXIT_CRITICAL(&ui_mux);
        if (still_need) {
          drawInfoPanelUnlocked(nullptr);
          drawProgressBarUnlocked();
        }
        tftUnlock();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(30));
  }
}
#endif

static bool isGimbalBusy() {
  return demo_mode != OWL_DEMO_IDLE ||
         ctrl.state == OWL_GIMBAL_STATE_MOVING ||
         ctrl.state == OWL_GIMBAL_STATE_SETTLING;
}

static void stopAllMotion(const char *label) {
  demo_mode = OWL_DEMO_IDLE;
  dwelling = false;
  scan_idx = 0;
  OwlSquareStop(&sq);
#ifdef ARDUINO_ARCH_ESP32
  invalidateSquareSnap();
#endif
  strncpy(status_label, label, sizeof(status_label) - 1);
  status_label[sizeof(status_label) - 1] = '\0';
  OwlGimbalStop(&ctrl, scan_id_counter, millis());
  applyOutputs();
  if (strcmp(label, "SQ DONE") != 0) {
#ifdef ARDUINO_ARCH_ESP32
    if (ui_task_started) {
      portENTER_CRITICAL(&ui_mux);
      ui_need_stop_redraw = true;
      portEXIT_CRITICAL(&ui_mux);
    }
    /* Non-blocking fast path: draw immediately if mutex is free; otherwise tftSquareTask guarantees redraw. */
    if (tftLock(0)) {
      portENTER_CRITICAL(&ui_mux);
      ui_need_stop_redraw = false;
      portEXIT_CRITICAL(&ui_mux);
      drawInfoPanelUnlocked(nullptr);
      drawProgressBarUnlocked();
      tftUnlock();
    }
#else
    drawInfoPanel(nullptr);
    drawProgressBar();
#endif
  }
}

static bool stopIfUnsafe() {
  if (digitalRead(OWL_LOCAL_STOP_PIN) == LOW) {
    if (demo_mode != OWL_DEMO_IDLE || ctrl.armed || ctrl.pwm_enabled) {
      stopAllMotion("BTN STOP");
      Serial.println("EVENT LOCAL_BTN_STOP pwm=0 armed=0 (laser_power=external_manual)");
    }
    return true;
  }
  if ((demo_mode != OWL_DEMO_IDLE || ctrl.armed || ctrl.pwm_enabled) &&
      OwlDemoWatchdogExpired(millis(), last_external_ping_ms, OWL_DEMO_WATCHDOG_MS)) {
    stopAllMotion("WDG TIMEOUT");
    Serial.println("FAULT WATCHDOG_TIMEOUT pwm=0 armed=0");
    return true;
  }
  return false;
}

static void finishScan(const char *label) {
  stopAllMotion(label);
}

static void dispatchNextPoint() {
  if (stopIfUnsafe()) return;
  while (scan_idx < scan.count && scan.points[scan_idx].status == OWL_SCAN_PT_OOB) {
    ++scan_idx;
  }
  if (scan_idx >= scan.count) {
    Serial.printf("SCAN_DONE done=%u oob=%u\n", (unsigned)done_count, (unsigned)scan.oob_count);
    finishScan("DONE");
    return;
  }

  OwlScanPoint *pt = &scan.points[scan_idx];
  OwlGimbalMoveCmd m = {};
  m.session_id = ctrl.active_session_id;
  m.cal_id = ctrl.cal.cal_id;
  m.scan_id = scan_id_counter;
  m.point_id = (uint32_t)(scan_idx + 1u);
  m.seq = cmd_seq++;
  m.target_pan_cdeg = pt->pan_cdeg;
  m.target_tilt_cdeg = pt->tilt_cdeg;
  m.settle_ms = 200u;

  OwlGimbalStatus st = OwlGimbalCommandMove(&ctrl, &m, millis());
  applyOutputs();
  if (st != OWL_GIMBAL_OK) {
    Serial.printf("ERR SCAN_MOVE idx=%u code=%d\n", (unsigned)scan_idx, (int)st);
    finishScan("ERROR");
    return;
  }

  pt->status = OWL_SCAN_PT_MOVING;
  drawCell(pt->row, pt->col, COL_MOVING);
  drawInfoPanel(pt);
}

static void startScan(int corners_only) {
  if (!ctrl.calibrated) {
    Serial.println("ERR START requires CAL_DEFAULT VERIFIED or CAL ... VERIFIED");
    return;
  }
  if (!ctrl.armed) {
    Serial.println("ERR START requires ARM <session_id>");
    return;
  }
  if (!OwlDemoIsCommandAllowed(demo_mode, corners_only ? OWL_CMD_CORNERS : OWL_CMD_START) || isGimbalBusy()) {
    Serial.println("ERR BUSY stop active mode first");
    return;
  }
  int build_rc = sq_hom.valid
    ? OwlGroundScanBuildFromHomography(&scan, &geom, &ctrl.cal, &sq_hom, corners_only)
    : (sq_custom_valid
        ? OwlGroundScanBuildFromCorners(&scan, &geom, &ctrl.cal,
                                        sq_custom_pan_cdeg, sq_custom_tilt_cdeg,
                                        corners_only)
        : OwlGroundScanBuild(&scan, &geom, &ctrl.cal, corners_only));
  if (build_rc != 0) {
    Serial.println("ERR SCAN_BUILD");
    return;
  }
  ++scan_id_counter;
  scan_idx = 0;
  done_count = 0;
  dwelling = false;
  last_external_ping_ms = millis();
  demo_mode = OWL_DEMO_GRID_SCAN;
  strncpy(status_label, corners_only ? "CORNERS" : "SCANNING", sizeof(status_label) - 1);
  drawFullUI();
  Serial.printf("OK %s total=%u reachable=%u oob=%u\n",
                corners_only ? "CORNERS" : "START",
                (unsigned)scan.count,
                (unsigned)scan.reachable_count,
                (unsigned)scan.oob_count);
  dispatchNextPoint();
}

static bool parseU32(const char *s, uint32_t *out) {
  if (!s || !*s) return false;
  for (const char *p = s; *p; ++p) {
    if (*p < '0' || *p > '9') return false;
  }
  errno = 0;
  char *end = nullptr;
  unsigned long v = strtoul(s, &end, 10);
  if (errno != 0 || end == s || *end != '\0' || v > 0xFFFFFFFFul) return false;
  *out = (uint32_t)v;
  return true;
}

static bool parseFloatStrict(const char *s, float *out) {
  if (!s || !*s) return false;
  errno = 0;
  char *end = nullptr;
  double v = strtod(s, &end);
  if (errno != 0 || end == s || *end != '\0' || !isfinite(v)) return false;
  *out = (float)v;
  return true;
}

static bool parseDoubleStrict(const char *s, double *out) {
  if (!s || !*s) return false;
  errno = 0;
  char *end = nullptr;
  double v = strtod(s, &end);
  if (errno != 0 || end == s || *end != '\0' || !isfinite(v)) return false;
  *out = v;
  return true;
}

static void handleCommand(char *line) {
  char *argv[16];
  int argc = 0;
  char *p = line;
  while (*p) {
    while (*p == ' ' || *p == '\t') ++p;
    if (!*p) break;
    if (argc >= 16) { Serial.println("ERR TOO_MANY_ARGS"); return; }
    argv[argc++] = p;
    while (*p && *p != ' ' && *p != '\t') ++p;
    if (*p) *p++ = '\0';
  }
  if (argc == 0) return;

  /* Check expiry before processing a late PING or accepting a new command. */
  bool stopped = stopIfUnsafe();
  uint32_t now = millis();
  if (strcmp(argv[0], "HELP") == 0) {
    Serial.println("CMDS: HELP | STATUS | PING | STOP | CAL_DEFAULT VERIFIED | ARM <session> | FLIP pan|tilt | HOME | GOTO <pan> <tilt> | AIM <pan> <tilt> | CORNERS | START | SQUARE [laps] | SQSPEED <20..120> | SQCORNERS <p0 t0..p3 t3|CLEAR> | SQHOMOG <tref h0..h7|CLEAR> | GEOM <H> <y0> <y1> <xhalf> <tilt_ref> <rows> <cols>");
    return;
  }
  if (strcmp(argv[0], "PING") == 0 && argc == 1) {
    if (stopped) { Serial.println("ERR STOPPED"); return; }
    last_external_ping_ms = now;
    OwlGimbalHeartbeat(&ctrl, now);
    Serial.println("OK PONG");
    return;
  }
  if (strcmp(argv[0], "IR") == 0 && argc == 1) {
    int16_t obj_d = 0;
    int16_t amb_d = 0;
    bool ov = false;
    bool oe = false;
    uint32_t oseq = 0u;
    uint32_t ots = 0u;
    bool av = false;
    uint32_t ats = 0u;
#ifdef ARDUINO_ARCH_ESP32
    portENTER_CRITICAL(&env_mux);
#endif
    obj_d = ir_obj_deci_c;
    amb_d = ir_amb_deci_c;
    ov = ir_obj_valid;
    oe = ir_obj_err;
    oseq = ir_obj_seq;
    ots = ir_obj_ts_ms;
    av = ir_amb_valid;
    ats = ir_amb_ts_ms;
#ifdef ARDUINO_ARCH_ESP32
    portEXIT_CRITICAL(&env_mux);
#endif
    uint32_t age_ms = (oseq > 0u) ? (uint32_t)(now - ots) : 0u;
    const char *status = "ok";
    uint8_t valid_flag = 0u;
    if (oe) {
      status = "error";
    } else if (oseq == 0u || !ov) {
      status = "unmeasured";
    } else if (age_ms > IR_OBJ_STALE_MS) {
      status = "stale";
    } else {
      status = "ok";
      valid_flag = 1u;
    }
    uint8_t amb_valid_flag = (av && (uint32_t)(now - ats) <= IR_AMB_STALE_MS) ? 1u : 0u;
    Serial.printf("OK IR t_obj=%.1f t_amb=%.1f valid=%u amb_valid=%u seq=%lu age_ms=%lu status=%s offset_pan=%+.2f offset_tilt=%+.2f\n",
                  obj_d / 10.0f, amb_d / 10.0f, (unsigned)valid_flag, (unsigned)amb_valid_flag,
                  (unsigned long)oseq, (unsigned long)age_ms, status,
                  ir_offset_pan_cdeg / 100.0f, ir_offset_tilt_cdeg / 100.0f);
    return;
  }
  if (strcmp(argv[0], "IROFFSET") == 0 && argc == 3) {
    char *ep1 = nullptr;
    char *ep2 = nullptr;
    double dp = strtod(argv[1], &ep1);
    double dt = strtod(argv[2], &ep2);
    if (ep1 == argv[1] || *ep1 != '\0' || ep2 == argv[2] || *ep2 != '\0' ||
        !isfinite(dp) || !isfinite(dt) || dp < -20.0 || dp > 20.0 || dt < -20.0 || dt > 20.0) {
      Serial.println("ERR IROFFSET range [-20, 20]");
      return;
    }
    ir_offset_pan_cdeg = (int32_t)llround(dp * 100.0);
    ir_offset_tilt_cdeg = (int32_t)llround(dt * 100.0);
    Serial.printf("OK IROFFSET pan=%+.2f tilt=%+.2f\n",
                  ir_offset_pan_cdeg / 100.0f, ir_offset_tilt_cdeg / 100.0f);
    return;
  }
  if (strcmp(argv[0], "STATUS") == 0) {
    const char *mname = (demo_mode == OWL_DEMO_GRID_SCAN) ? "SCAN" :
                        (demo_mode == OWL_DEMO_SQUARE) ? "SQUARE" : "IDLE";
    Serial.printf("STATUS mode=%s cal=%u armed=%u pwm=%u done=%u/%u oob=%u pan=%+.1f tilt=%+.1f\n",
                  mname, (unsigned)ctrl.calibrated, (unsigned)ctrl.armed, (unsigned)ctrl.pwm_enabled,
                  (unsigned)done_count, (unsigned)scan.reachable_count,
                  (unsigned)scan.oob_count, ctrl.current_pan_cdeg / 100.0f, ctrl.current_tilt_cdeg / 100.0f);
    return;
  }
  if (strcmp(argv[0], "STOP") == 0) {
    stopAllMotion("STOPPED");
    Serial.println("OK STOP pwm=0 armed=0 (laser_power=external_manual)");
    return;
  }
  if (stopped) { Serial.println("ERR STOPPED"); return; }
  if (strcmp(argv[0], "CAL_DEFAULT") == 0 && argc == 2 && strcmp(argv[1], "VERIFIED") == 0) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_CAL_DEFAULT) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    OwlGimbalCalibration cal = {};
    cal.cal_id = 1u;
    cal.pan.min_cdeg = -7500; cal.pan.max_cdeg = 7000;
    cal.pan.center_us = 1350; cal.pan.min_us = 600; cal.pan.max_us = 2350;
    cal.pan.us_per_100deg = 1000; cal.pan.direction = pan_dir;
    cal.tilt.min_cdeg = -7000; cal.tilt.max_cdeg = 12500;
    cal.tilt.center_us = 1750; cal.tilt.min_us = 500; cal.tilt.max_us = 2450;
    cal.tilt.us_per_100deg = 1000; cal.tilt.direction = tilt_dir;
    cal.max_speed_cdeg_s = 7000;
    cal.max_accel_cdeg_s2 = 14000;
    cal.update_period_ms = 20;
    cal.default_settle_ms = 200;
    cal.watchdog_timeout_ms = OWL_DEMO_WATCHDOG_MS;
    cal.clearance_verified = 1;
    OwlGimbalStatus st = OwlGimbalSetCalibration(&ctrl, &cal, now);
    applyOutputs();
    if (st == OWL_GIMBAL_OK) {
      sq_custom_valid = false;
      sq_hom.valid = 0u;
      OwlGroundScanBuild(&scan, &geom, &ctrl.cal, 0);
      drawFullUI();
      Serial.printf("OK CAL_DEFAULT cal_id=1 armed=0 pan_dir=%d tilt_dir=%d watchdog_ms=%lu\n",
                    (int)pan_dir, (int)tilt_dir, (unsigned long)OWL_DEMO_WATCHDOG_MS);
    } else {
      Serial.printf("ERR CAL code=%d\n", (int)st);
    }
    return;
  }
  if (strcmp(argv[0], "FLIP") == 0 && argc == 2) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_FLIP) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    int8_t next_pan_dir = pan_dir;
    int8_t next_tilt_dir = tilt_dir;
    if (strcmp(argv[1], "pan") == 0) {
      next_pan_dir = (int8_t)-pan_dir;
    } else if (strcmp(argv[1], "tilt") == 0) {
      next_tilt_dir = (int8_t)-tilt_dir;
    } else {
      Serial.println("ERR FLIP axis must be pan or tilt");
      return;
    }
    if (ctrl.calibrated) {
      OwlGimbalCalibration cal = ctrl.cal;
      cal.pan.direction = next_pan_dir;
      cal.tilt.direction = next_tilt_dir;
      OwlGimbalStatus st = OwlGimbalSetCalibration(&ctrl, &cal, now);
      if (st != OWL_GIMBAL_OK) {
        Serial.printf("ERR FLIP code=%d\n", (int)st);
        return;
      }
      applyOutputs();
    }
    pan_dir = next_pan_dir;
    tilt_dir = next_tilt_dir;
    OwlGroundScanBuild(&scan, &geom, ctrl.calibrated ? &ctrl.cal : nullptr, 0);
    drawFullUI();
    Serial.printf("OK FLIP pan_dir=%d tilt_dir=%d\n", (int)pan_dir, (int)tilt_dir);
    return;
  }
  if (strcmp(argv[0], "ARM") == 0 && argc == 2) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_ARM) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    uint32_t sid = 0;
    if (OwlDemoParseU32Range(argv[1], 1u, 0xFFFFFFFFu, &sid) != 0) {
      Serial.println("ERR ARM session");
      return;
    }
    OwlGimbalStatus st = OwlGimbalBeginSession(&ctrl, sid, now);
    if (st == OWL_GIMBAL_OK) {
      cmd_seq = 1;
      last_external_ping_ms = now;
      drawInfoPanel(nullptr);
      Serial.printf("OK ARM session=%lu\n", (unsigned long)sid);
    } else {
      Serial.printf("ERR ARM code=%d\n", (int)st);
    }
    return;
  }
  if (strcmp(argv[0], "GEOM") == 0 && argc == 8) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_GEOM) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    OwlGroundGeom ng = geom;
    if (OwlDemoParseGeomArgs(argv[1], argv[2], argv[3], argv[4],
                             argv[5], argv[6], argv[7], &ng) != 0) {
      Serial.println("ERR GEOM invalid");
      return;
    }
    OwlGroundScan tmp_scan;
    if (OwlGroundScanBuild(&tmp_scan, &ng, ctrl.calibrated ? &ctrl.cal : nullptr, 0) != 0) {
      Serial.println("ERR GEOM invalid");
      return;
    }
    geom = ng;
    scan = tmp_scan;
    drawFullUI();
    Serial.printf("OK GEOM H=%.1fcm Y=%.1f..%.1fcm %ux%u reachable=%u oob=%u\n",
                  geom.height_mm / 10.0f, geom.y_near_mm / 10.0f, geom.y_far_mm / 10.0f,
                  (unsigned)geom.rows, (unsigned)geom.cols,
                  (unsigned)scan.reachable_count, (unsigned)scan.oob_count);
    return;
  }
  if ((strcmp(argv[0], "HOME") == 0 && argc == 1) ||
      (strcmp(argv[0], "GOTO") == 0 && argc == 3)) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_GOTO) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    if (stopIfUnsafe()) return;
    if (!ctrl.calibrated) { Serial.println("ERR GOTO requires CAL_DEFAULT VERIFIED"); return; }
    if (!ctrl.armed) { Serial.println("ERR GOTO requires ARM <session_id>"); return; }
    double pan_deg = 0.0, tilt_deg = 0.0;
    if (strcmp(argv[0], "GOTO") == 0) {
      errno = 0;
      char *ep = nullptr;
      pan_deg = strtod(argv[1], &ep);
      if (errno != 0 || ep == argv[1] || *ep != '\0' || !isfinite(pan_deg) ||
          pan_deg < -180.0 || pan_deg > 180.0) {
        Serial.println("ERR GOTO pan");
        return;
      }
      errno = 0;
      ep = nullptr;
      tilt_deg = strtod(argv[2], &ep);
      if (errno != 0 || ep == argv[2] || *ep != '\0' || !isfinite(tilt_deg) ||
          tilt_deg < -180.0 || tilt_deg > 180.0) {
        Serial.println("ERR GOTO tilt");
        return;
      }
    }
    OwlGimbalMoveCmd m = {};
    m.session_id = ctrl.active_session_id;
    m.cal_id = ctrl.cal.cal_id;
    m.scan_id = 0u;
    m.point_id = 0u;
    m.seq = cmd_seq++;
    m.target_pan_cdeg = (int32_t)lround(pan_deg * 100.0);
    m.target_tilt_cdeg = (int32_t)lround(tilt_deg * 100.0);
    m.settle_ms = 150u;
    OwlGimbalStatus st = OwlGimbalCommandMove(&ctrl, &m, now);
    if (st != OWL_GIMBAL_OK) {
      Serial.printf("ERR GOTO code=%d\n", (int)st);
      return;
    }
    last_external_ping_ms = now;
    OwlGimbalHeartbeat(&ctrl, now);
    if (stopIfUnsafe()) return;
    applyOutputs();
    Serial.printf("OK %s pan=%+.1f tilt=%+.1f (hold until STOP/watchdog)\n",
                  argv[0], pan_deg, tilt_deg);
    return;
  }
  if (strcmp(argv[0], "CORNERS") == 0 && argc == 1) {
    startScan(1);
    return;
  }
  if (strcmp(argv[0], "START") == 0 && argc == 1) {
    startScan(0);
    return;
  }
  if (strcmp(argv[0], "SQSPEED") == 0 && argc == 2) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_SQSPEED) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    uint32_t spd = 0;
    if (OwlDemoParseU32Range(argv[1], 20u, 120u, &spd) != 0) {
      Serial.println("ERR SQSPEED must be 20..120");
      return;
    }
    sq_target_deg_s = (float)spd;
    Serial.printf("OK SQSPEED deg_s=%lu (trap cruise)\n", (unsigned long)spd);
    return;
  }
  if (strcmp(argv[0], "AIM") == 0 && argc == 3) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_AIM)) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    if (stopIfUnsafe()) return;
    if (!ctrl.calibrated) { Serial.println("ERR AIM requires CAL_DEFAULT VERIFIED"); return; }
    if (!ctrl.armed) { Serial.println("ERR AIM requires ARM <session_id>"); return; }
    double pan_deg = 0.0, tilt_deg = 0.0;
    if (!parseDoubleStrict(argv[1], &pan_deg) || pan_deg < -180.0 || pan_deg > 180.0) {
      Serial.println("ERR AIM pan");
      return;
    }
    if (!parseDoubleStrict(argv[2], &tilt_deg) || tilt_deg < -180.0 || tilt_deg > 180.0) {
      Serial.println("ERR AIM tilt");
      return;
    }
    /* Interruptible real-time aiming in IDLE: immediately retarget without 150ms settle lockout. */
    ctrl.state = OWL_GIMBAL_STATE_IDLE;
    OwlGimbalMoveCmd m = {};
    m.session_id = ctrl.active_session_id;
    m.cal_id = ctrl.cal.cal_id;
    m.scan_id = 0u;
    m.point_id = 0u;
    m.seq = cmd_seq++;
    m.target_pan_cdeg = (int32_t)lround(pan_deg * 100.0);
    m.target_tilt_cdeg = (int32_t)lround(tilt_deg * 100.0);
    m.settle_ms = 1u;
    OwlGimbalStatus st = OwlGimbalCommandMove(&ctrl, &m, now);
    if (st != OWL_GIMBAL_OK) {
      Serial.printf("ERR AIM code=%d\n", (int)st);
      return;
    }
    if (stopIfUnsafe()) return;
    applyOutputs();
    Serial.printf("OK AIM pan=%+.1f tilt=%+.1f\n", pan_deg, tilt_deg);
    return;
  }
  if (strcmp(argv[0], "SQHOMOG") == 0 && (argc == 2 || argc == 10)) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_SQHOMOG) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    if (argc == 2 && strcmp(argv[1], "CLEAR") == 0) {
      sq_hom.valid = 0u;
      Serial.println("OK SQHOMOG mode=geom");
      return;
    }
    if (argc != 10) {
      Serial.println("ERR SQHOMOG requires tref + 8 params or CLEAR");
      return;
    }
    if (!ctrl.calibrated) {
      Serial.println("ERR SQHOMOG requires CAL_DEFAULT VERIFIED");
      return;
    }
    OwlHomography nh = {};
    if (!parseDoubleStrict(argv[1], &nh.tref_deg) || nh.tref_deg < -180.0 || nh.tref_deg > 180.0) {
      Serial.println("ERR SQHOMOG invalid tref");
      return;
    }
    for (int i = 0; i < 8; ++i) {
      if (!parseDoubleStrict(argv[2 + i], &nh.h[i])) {
        Serial.println("ERR SQHOMOG invalid coeff");
        return;
      }
    }
    nh.valid = 1u;
    for (int r = 0; r <= 4; ++r) {
      double v = (double)r * 0.25;
      for (int c = 0; c <= 4; ++c) {
        double u = (double)c * 0.25;
        int32_t p = 0, t = 0;
        uint16_t pu = 0, tu = 0;
        if (OwlHomographyEval(&nh, u, v, &p, &t) != 0 ||
            OwlGimbalAngleToPulse(&ctrl.cal.pan, p, &pu) != 0 ||
            OwlGimbalAngleToPulse(&ctrl.cal.tilt, t, &tu) != 0) {
          Serial.printf("ERR SQHOMOG oob r=%d c=%d\n", r, c);
          return;
        }
      }
    }
    sq_hom = nh;
    Serial.println("OK SQHOMOG mode=homography");
    return;
  }
  if (strcmp(argv[0], "SQCORNERS") == 0 && (argc == 2 || argc == 9)) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_SQCORNERS) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    if (argc == 2 && strcmp(argv[1], "CLEAR") == 0) {
      sq_custom_valid = false;
      Serial.println("OK SQCORNERS mode=geom");
      return;
    }
    if (argc != 9) {
      Serial.println("ERR SQCORNERS requires 8 angles (p0 t0 p1 t1 p2 t2 p3 t3) or CLEAR");
      return;
    }
    if (!ctrl.calibrated) {
      Serial.println("ERR SQCORNERS requires CAL_DEFAULT VERIFIED");
      return;
    }
    int32_t np[4], nt[4];
    for (int i = 0; i < 4; ++i) {
      float pf = 0.0f, tf = 0.0f;
      if (!parseFloatStrict(argv[1 + i * 2], &pf) || !parseFloatStrict(argv[2 + i * 2], &tf)) {
        Serial.println("ERR SQCORNERS invalid number");
        return;
      }
      np[i] = (int32_t)lround((double)pf * 100.0);
      nt[i] = (int32_t)lround((double)tf * 100.0);
      uint16_t pu = 0, tu = 0;
      if (OwlGimbalAngleToPulse(&ctrl.cal.pan, np[i], &pu) != 0 ||
          OwlGimbalAngleToPulse(&ctrl.cal.tilt, nt[i], &tu) != 0) {
        Serial.printf("ERR SQCORNERS corner=%d out_of_limits\n", i);
        return;
      }
    }
    for (int i = 0; i < 4; ++i) {
      sq_custom_pan_cdeg[i] = np[i];
      sq_custom_tilt_cdeg[i] = nt[i];
    }
    sq_custom_valid = true;
    sq_hom.valid = 0u;
    Serial.println("OK SQCORNERS mode=custom_4pt");
    return;
  }
  if (strcmp(argv[0], "SQUARE") == 0 && (argc == 1 || argc == 2)) {
    if (!OwlDemoIsCommandAllowed(demo_mode, OWL_CMD_SQUARE) || isGimbalBusy()) {
      Serial.println("ERR BUSY stop active mode first");
      return;
    }
    uint32_t laps = 1;
    if (argc == 2 && OwlDemoParseU32Range(argv[1], 1u, 5u, &laps) != 0) {
      Serial.println("ERR SQUARE laps must be 1..5");
      return;
    }
    if (!ctrl.calibrated) { Serial.println("ERR SQUARE requires CAL_DEFAULT VERIFIED"); return; }
    if (!ctrl.armed) { Serial.println("ERR SQUARE requires ARM <session_id>"); return; }
    OwlSquareConfig sq_cfg;
    OwlSquareConfigDefault(&sq_cfg);
    sq_cfg.target_deg_s = sq_target_deg_s;
    int sq_rc = sq_hom.valid
      ? OwlSquareStartHomography(&sq, &geom, &ctrl.cal, &sq_cfg, (uint8_t)laps,
                                 &sq_hom, ctrl.pan_us, ctrl.tilt_us, now)
      : (sq_custom_valid
          ? OwlSquareStartCorners(&sq, &geom, &ctrl.cal, &sq_cfg, (uint8_t)laps,
                                  sq_custom_pan_cdeg, sq_custom_tilt_cdeg,
                                  ctrl.pan_us, ctrl.tilt_us, now)
          : OwlSquareStart(&sq, &geom, &ctrl.cal, &sq_cfg, (uint8_t)laps,
                           ctrl.pan_us, ctrl.tilt_us, now));
    if (sq_rc != 0) {
      Serial.println("ERR SQUARE OOB or invalid geometry");
      return;
    }
    last_external_ping_ms = now;
    demo_mode = OWL_DEMO_SQUARE;
    sq_ui_div = 0;
    sq_prev_edge = 0xFF;
    sq_ticks = 0;
    sq_max_dt_us = 0;
    sq_overruns = 0;
#ifdef ARDUINO_ARCH_ESP32
    sq_last_tick_us = micros();
#else
    sq_last_tick_us = now * 1000u;
#endif
    ctrl.pwm_enabled = 1u;
    ctrl.state = OWL_GIMBAL_STATE_MOVING;
    ctrl.pan_us = sq.out_pan_us;
    ctrl.tilt_us = sq.out_tilt_us;
    ctrl.current_pan_cdeg = sq.cur_pan_cdeg;
    ctrl.current_tilt_cdeg = sq.cur_tilt_cdeg;
    OwlGimbalHeartbeat(&ctrl, now);
    if (stopIfUnsafe()) return;
    applyOutputs();
#ifdef ARDUINO_ARCH_ESP32
    if (ui_task_started) {
      publishSquareSnap(true, true, true);
    } else {
      drawSquareFullUI();
      drawSquareFrame();
    }
#else
    drawSquareFullUI();
    drawSquareFrame();
#endif
    Serial.printf("OK SQUARE laps=%lu speed=%.0fdeg/s dwell_ms=%lu\n",
                  (unsigned long)laps, (double)sq.cfg.target_deg_s, (unsigned long)sq.cfg.dwell_ms);
    return;
  }

  Serial.println("ERR UNKNOWN");
}

static void esp_dht_drive_low(void *ctx) {
  (void)ctx;
  pinMode(OWL_DHT11_PIN, OUTPUT);
  digitalWrite(OWL_DHT11_PIN, LOW);
}

static void esp_dht_release(void *ctx) {
  (void)ctx;
  pinMode(OWL_DHT11_PIN, INPUT_PULLUP);
}

static int esp_dht_read_pin(void *ctx) {
  (void)ctx;
  return gpio_get_level((gpio_num_t)OWL_DHT11_PIN);
}

static uint32_t esp_dht_now_us(void *ctx) {
  (void)ctx;
  return (uint32_t)micros();
}

static void esp_dht_delay_ms(void *ctx, uint32_t ms) {
  (void)ctx;
#ifdef ARDUINO_ARCH_ESP32
  delay(ms);
#else
  delay(ms);
#endif
}

static int esp_bh_write(void *ctx, uint8_t addr, const uint8_t *data, size_t len) {
  (void)ctx;
  Wire.beginTransmission(addr);
  size_t n = Wire.write(data, len);
  if (n != len) return -1;
  return (Wire.endTransmission(true) == 0) ? 0 : -1;
}

static int esp_bh_read(void *ctx, uint8_t addr, uint8_t *data, size_t len) {
  (void)ctx;
  size_t got = Wire.requestFrom((int)addr, (int)len, 1);
  if (got != len) {
    return -1;
  }
  for (size_t i = 0; i < len; ++i) {
    int v = Wire.read();
    if (v < 0) return -1;
    data[i] = (uint8_t)v;
  }
  return 0;
}

#ifdef ARDUINO_ARCH_ESP32
static void envSensorTask(void *arg) {
  (void)arg;
  /* GD60914F I2C on hardware 3V3/GND: SDA=GPIO33 (black), SCL=GPIO32 (yellow), 20 kHz. */
  pinMode(OWL_IR_SDA_PIN, INPUT_PULLUP);
  pinMode(OWL_IR_SCL_PIN, INPUT_PULLUP);
  Wire.begin(OWL_IR_SDA_PIN, OWL_IR_SCL_PIN);
  Wire.setClock(20000u);
  vTaskDelay(pdMS_TO_TICKS(500));
  Serial.println("[ENV] GD60914F I2C task ready (addr=0x18, SDA=33, SCL=32, 20kHz)");

  uint32_t cycle = 0u;
  for (;;) {
    uint16_t ack = 0u;
    uint16_t raw = 0u;
    bool ok = irReadReg16LE(0x1F, &ack);
    if (ok && ack == 0x55AAu) {
      vTaskDelay(pdMS_TO_TICKS(550));
      if (irReadReg16LE(0x1C, &raw)) {
        irRecordObjSample((int16_t)raw, millis());
      } else {
        irRecordObjError();
      }
    } else {
      irRecordObjError();
    }

    if ((cycle % 4u) == 0u) {
      ack = 0u; raw = 0u;
      if (irReadReg16LE(0x1E, &ack) && ack == 0x55AAu) {
        vTaskDelay(pdMS_TO_TICKS(550));
        if (irReadReg16LE(0x1C, &raw)) {
          irRecordAmbSample((int16_t)raw, millis());
        } else {
          irRecordAmbError();
        }
      } else {
        irRecordAmbError();
      }
    }
    cycle++;
    vTaskDelay(pdMS_TO_TICKS(100));
  }
}
#endif

void setup() {
  Serial.begin(115200);
  pinMode(OWL_TFT_PIN_CS, OUTPUT);
  digitalWrite(OWL_TFT_PIN_CS, HIGH);
  pinMode(OWL_LOCAL_STOP_PIN, INPUT_PULLUP);

  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);

  OwlGimbalInit(&ctrl, millis());
  OwlGroundGeomDefault(&geom);
  /* Bench-calibrated defaults for current gimbal mounting posture (1m x 1m). */
  geom.y_near_mm = 500;
  geom.y_far_mm = 1500;
  geom.x_half_mm = 500;
  geom.tilt_ref_cdeg = 3500;
  OwlGroundScanBuild(&scan, &geom, nullptr, 0);

  tft_ready = tft.init();
  if (tft_ready) {
    tft.setRotation(OWL_TFT_ROTATION);
    drawFullUI();
  }
#ifdef ARDUINO_ARCH_ESP32
  tft_draw_mtx = xSemaphoreCreateMutex();
  if (tft_draw_mtx != nullptr) {
    ui_task_started = (xTaskCreatePinnedToCore(tftSquareTask, "tft_sq_ui", 4096, nullptr, 1, nullptr, 0) == pdPASS);
    xTaskCreatePinnedToCore(envSensorTask, "env_hud", 4096, nullptr, 2, nullptr, 0);
  }
  if (!ui_task_started) {
    Serial.println("[Thermo_Owl] WARN tftSquareTask not started; falling back to sync UI draw");
  }
#endif
  last_loop_ms = millis();
  Serial.println("[Thermo_Owl] 1m x 1m laser scan demo ready (disarmed, PWM disabled)");
  Serial.println("Use: CAL_DEFAULT VERIFIED -> ARM 1 -> CORNERS / START / STOP");
}

void loop() {
  stopIfUnsafe();

  size_t budget = OWL_SERIAL_BUDGET_BYTES;
  while (budget > 0 && Serial.available() > 0) {
    uint8_t b = (uint8_t)Serial.read();
    --budget;
    if (b == '\r' || b == '\n') {
      if (cmd_overflow) {
        cmd_len = 0;
        cmd_overflow = false;
        cmd_bad_char = false;
        Serial.println("ERR OVERFLOW");
      } else if (cmd_bad_char) {
        cmd_len = 0;
        cmd_bad_char = false;
        Serial.println("ERR BAD_CHAR");
      } else if (cmd_len > 0) {
        cmd_buf[cmd_len] = '\0';
        cmd_len = 0;
        handleCommand(cmd_buf);
      }
    } else if (!cmd_overflow && !cmd_bad_char) {
      if (!OwlDemoLineCharValid(b)) {
        cmd_bad_char = true;
      } else if (cmd_len + 1 >= sizeof(cmd_buf)) {
        cmd_overflow = true;
      } else {
        cmd_buf[cmd_len++] = (char)b;
      }
    }
  }

  if (stopIfUnsafe()) return;
  uint32_t now = millis();
  if ((uint32_t)(now - last_loop_ms) >= 20u) {
    last_loop_ms = ((uint32_t)(now - last_loop_ms) > 100u) ? now : (last_loop_ms + 20u);
    if (demo_mode == OWL_DEMO_SQUARE) {
#ifdef ARDUINO_ARCH_ESP32
      uint32_t tick_us = micros();
#else
      uint32_t tick_us = now * 1000u;
#endif
      uint32_t dt_us = (uint32_t)(tick_us - sq_last_tick_us);
      sq_last_tick_us = tick_us;
      if (sq_ticks > 0u) {
        if (dt_us > sq_max_dt_us) sq_max_dt_us = dt_us;
        if (dt_us > 25000u) sq_overruns++;
      }
      sq_ticks++;
      if (OwlSquareTick(&sq, now)) {
        ctrl.pan_us = sq.out_pan_us;
        ctrl.tilt_us = sq.out_tilt_us;
        ctrl.current_pan_cdeg = sq.cur_pan_cdeg;
        ctrl.current_tilt_cdeg = sq.cur_tilt_cdeg;
        if (sq.output_changed) {
          applyOutputs();
        }
        bool edge_changed = false;
        if (sq.phase == OWL_SQ_EDGE && sq.cur_edge != sq_prev_edge) {
          sq_prev_edge = sq.cur_edge;
          edge_changed = true;
          Serial.printf("SQ_EDGE lap=%u/%u edge=%u/4 x=%ldcm y=%ldcm\n",
                        (unsigned)(sq.cur_lap + 1u), (unsigned)sq.total_laps,
                        (unsigned)(sq.cur_edge + 1u),
                        (long)(sq.cur_x_mm / 10), (long)(sq.cur_y_mm / 10));
        }
#ifdef ARDUINO_ARCH_ESP32
        if (++sq_ui_div >= 2u || edge_changed || sq.phase == OWL_SQ_DONE) {
          sq_ui_div = 0u;
          if (ui_task_started) {
            publishSquareSnap(false, true, edge_changed || sq.phase == OWL_SQ_DONE);
          } else {
            drawSquareFrame();
          }
        }
#else
        if (++sq_ui_div >= 5u || edge_changed || sq.phase == OWL_SQ_DONE) {
          sq_ui_div = 0u;
          drawSquareFrame();
        }
#endif
        if (sq.phase == OWL_SQ_DONE) {
          demo_mode = OWL_DEMO_IDLE;
          OwlSquareStop(&sq);
          ctrl.state = OWL_GIMBAL_STATE_IDLE;
          OwlGimbalMoveCmd m = {};
          m.session_id = ctrl.active_session_id;
          m.cal_id = ctrl.cal.cal_id;
          m.scan_id = 0u;
          m.point_id = 0u;
          m.seq = cmd_seq++;
          m.target_pan_cdeg = 0;
          m.target_tilt_cdeg = 0;
          m.settle_ms = 150u;
          OwlGimbalStatus st = OwlGimbalCommandMove(&ctrl, &m, now);
          if (st == OWL_GIMBAL_OK) {
            strncpy(status_label, "SQ HOME", sizeof(status_label) - 1);
            status_label[sizeof(status_label) - 1] = '\0';
            applyOutputs();
            Serial.printf("SQUARE_DONE laps=%u ticks=%lu max_dt_us=%lu overruns=%lu returning_home=1 armed=1 (hold until STOP/watchdog)\n",
                          (unsigned)sq.total_laps, (unsigned long)sq_ticks,
                          (unsigned long)sq_max_dt_us, (unsigned long)sq_overruns);
          } else {
            stopAllMotion("SQ HOME ERR");
            Serial.printf("ERR SQ_HOME code=%d pwm=0 armed=0 (laser_power=external_manual)\n", (int)st);
          }
        }
      }
      return;
    }
    OwlGimbalSettled settled = {};
    int did_settle = OwlGimbalTick(&ctrl, now, &settled);
    applyOutputs();

    if (demo_mode == OWL_DEMO_GRID_SCAN && ctrl.state == OWL_GIMBAL_STATE_FAULT_TIMEOUT) {
      stopAllMotion("WDG TIMEOUT");
      Serial.println("FAULT WATCHDOG_TIMEOUT pwm=0 armed=0");
      return;
    }

    if (demo_mode == OWL_DEMO_GRID_SCAN && did_settle) {
      OwlScanPoint *pt = &scan.points[scan_idx];
      pt->status = OWL_SCAN_PT_DONE;
      ++done_count;
      drawCell(pt->row, pt->col, COL_DONE);
      drawInfoPanel(pt);
      drawProgressBar();
      Serial.printf("PT_DONE %u/%u r=%u c=%u x=%ldcm y=%ldcm pan=%+.1f tilt=%+.1f\n",
                    (unsigned)done_count, (unsigned)scan.reachable_count,
                    (unsigned)pt->row, (unsigned)pt->col,
                    (long)(pt->x_mm / 10), (long)(pt->y_mm / 10),
                    pt->pan_cdeg / 100.0f, pt->tilt_cdeg / 100.0f);
      dwelling = true;
      dwell_start_ms = now;
    } else if (demo_mode == OWL_DEMO_GRID_SCAN && dwelling) {
      if ((uint32_t)(now - dwell_start_ms) >= geom.dwell_ms) {
        dwelling = false;
        ++scan_idx;
        dispatchNextPoint();
      }
    }
  }
}

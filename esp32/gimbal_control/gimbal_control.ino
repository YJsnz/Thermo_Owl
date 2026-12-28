#include <Arduino.h>
#include <ESP32Servo.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gimbal_config.h"
#include "gimbal_controller.h"

static Servo pan_servo;
static Servo tilt_servo;
static OwlGimbalController ctrl;
static bool servos_attached = false;
static uint32_t last_loop_ms = 0;
static uint32_t step_seq = 100000u;
static char cmd_buf[128];
static size_t cmd_len = 0;

static void applyOutputs() {
  if (ctrl.pwm_enabled) {
    if (!servos_attached) {
      pan_servo.setPeriodHertz(OWL_GIMBAL_PWM_HZ);
      tilt_servo.setPeriodHertz(OWL_GIMBAL_PWM_HZ);
      pan_servo.attach(OWL_GIMBAL_PIN_PAN, OWL_GIMBAL_HARD_MIN_US, OWL_GIMBAL_HARD_MAX_US);
      tilt_servo.attach(OWL_GIMBAL_PIN_TILT, OWL_GIMBAL_HARD_MIN_US, OWL_GIMBAL_HARD_MAX_US);
      servos_attached = true;
    }
    pan_servo.writeMicroseconds(ctrl.pan_us);
    tilt_servo.writeMicroseconds(ctrl.tilt_us);
  } else {
#if !OWL_GIMBAL_SAFE_HOLD
    if (servos_attached) {
      pan_servo.detach();
      tilt_servo.detach();
      servos_attached = false;
    }
#endif
  }
}

static const char *stateName(OwlGimbalState st) {
  switch (st) {
    case OWL_GIMBAL_STATE_IDLE: return "IDLE";
    case OWL_GIMBAL_STATE_MOVING: return "MOVING";
    case OWL_GIMBAL_STATE_SETTLING: return "SETTLING";
    case OWL_GIMBAL_STATE_SETTLED: return "SETTLED";
    case OWL_GIMBAL_STATE_STOPPED: return "STOPPED";
    case OWL_GIMBAL_STATE_FAULT_TIMEOUT: return "FAULT_TIMEOUT";
    default: return "UNKNOWN";
  }
}

static void printStatus() {
  Serial.printf(
      "STATUS state=%s cal=%u cal_id=%lu pwm=%u pan_cdeg=%ld pan_us=%u tilt_cdeg=%ld tilt_us=%u\n",
      stateName(ctrl.state),
      (unsigned)ctrl.calibrated,
      (unsigned long)ctrl.cal.cal_id,
      (unsigned)ctrl.pwm_enabled,
      (long)ctrl.current_pan_cdeg,
      (unsigned)ctrl.pan_us,
      (long)ctrl.current_tilt_cdeg,
      (unsigned)ctrl.tilt_us);
}

static void printHelp() {
  Serial.println("Commands (115200 8N1):");
  Serial.println("  HELP");
  Serial.println("  STATUS");
  Serial.println("  CAL <cal_id> <pan_min_deg> <pan_max_deg> <tilt_min_deg> <tilt_max_deg>");
  Serial.println("  MOVE <scan_id> <point_id> <seq> <pan_deg> <tilt_deg>");
  Serial.println("  STEP <pan|tilt> <delta_deg>   (|delta_deg| <= 5.0)");
  Serial.println("  STOP [scan_id]");
  Serial.println("  HB");
}

static void handleCommand(char *line) {
  char *tok = strtok(line, " \t");
  if (!tok) return;

  uint32_t now = millis();

  if (strcmp(tok, "HELP") == 0) {
    printHelp();
    return;
  }
  if (strcmp(tok, "STATUS") == 0) {
    printStatus();
    return;
  }
  if (strcmp(tok, "HB") == 0) {
    OwlGimbalHeartbeat(&ctrl, now);
    Serial.println("OK HB");
    return;
  }
  if (strcmp(tok, "STOP") == 0) {
    char *s = strtok(nullptr, " \t");
    uint32_t scan_id = s ? (uint32_t)strtoul(s, nullptr, 10) : 0u;
    OwlGimbalStop(&ctrl, scan_id, now);
    applyOutputs();
    Serial.printf("OK STOP scan_id=%lu pwm=%u\n", (unsigned long)scan_id, (unsigned)ctrl.pwm_enabled);
    return;
  }
  if (strcmp(tok, "CAL") == 0) {
    char *a_id = strtok(nullptr, " \t");
    char *a_pmin = strtok(nullptr, " \t");
    char *a_pmax = strtok(nullptr, " \t");
    char *a_tmin = strtok(nullptr, " \t");
    char *a_tmax = strtok(nullptr, " \t");
    if (!a_id || !a_pmin || !a_pmax || !a_tmin || !a_tmax) {
      Serial.println("ERR CAL args");
      return;
    }
    OwlGimbalCalibration cal = {};
    cal.cal_id = (uint32_t)strtoul(a_id, nullptr, 10);
    cal.pan.min_cdeg = (int32_t)lroundf(strtof(a_pmin, nullptr) * 100.0f);
    cal.pan.max_cdeg = (int32_t)lroundf(strtof(a_pmax, nullptr) * 100.0f);
    cal.pan.center_us = OWL_GIMBAL_DEFAULT_CENTER_US;
    cal.pan.min_us = OWL_GIMBAL_DEFAULT_MIN_US;
    cal.pan.max_us = OWL_GIMBAL_DEFAULT_MAX_US;
    cal.pan.us_per_100deg = OWL_GIMBAL_DEFAULT_US_PER_100DEG;
    cal.pan.direction = 1;

    cal.tilt.min_cdeg = (int32_t)lroundf(strtof(a_tmin, nullptr) * 100.0f);
    cal.tilt.max_cdeg = (int32_t)lroundf(strtof(a_tmax, nullptr) * 100.0f);
    cal.tilt.center_us = OWL_GIMBAL_DEFAULT_CENTER_US;
    cal.tilt.min_us = OWL_GIMBAL_DEFAULT_MIN_US;
    cal.tilt.max_us = OWL_GIMBAL_DEFAULT_MAX_US;
    cal.tilt.us_per_100deg = OWL_GIMBAL_DEFAULT_US_PER_100DEG;
    cal.tilt.direction = 1;

    cal.max_speed_cdeg_s = OWL_GIMBAL_DEFAULT_SPEED_CDEG_S;
    cal.max_accel_cdeg_s2 = OWL_GIMBAL_DEFAULT_ACCEL_CDEG_S2;
    cal.update_period_ms = OWL_GIMBAL_DEFAULT_PERIOD_MS;
    cal.default_settle_ms = OWL_GIMBAL_DEFAULT_SETTLE_MS;
    cal.watchdog_timeout_ms = OWL_GIMBAL_DEFAULT_WATCHDOG_MS;

    OwlGimbalStatus st = OwlGimbalSetCalibration(&ctrl, &cal, now);
    applyOutputs();
    if (st == OWL_GIMBAL_OK) {
      Serial.printf("OK CAL cal_id=%lu\n", (unsigned long)cal.cal_id);
    } else {
      Serial.printf("ERR CAL code=%d\n", (int)st);
    }
    return;
  }
  if (strcmp(tok, "MOVE") == 0) {
    char *a_scan = strtok(nullptr, " \t");
    char *a_pt = strtok(nullptr, " \t");
    char *a_seq = strtok(nullptr, " \t");
    char *a_pan = strtok(nullptr, " \t");
    char *a_tilt = strtok(nullptr, " \t");
    if (!a_scan || !a_pt || !a_seq || !a_pan || !a_tilt) {
      Serial.println("ERR MOVE args");
      return;
    }
    OwlGimbalMoveCmd cmd = {};
    cmd.session_id = 1u;
    cmd.scan_id = (uint32_t)strtoul(a_scan, nullptr, 10);
    cmd.point_id = (uint32_t)strtoul(a_pt, nullptr, 10);
    cmd.seq = (uint32_t)strtoul(a_seq, nullptr, 10);
    cmd.cal_id = ctrl.cal.cal_id;
    cmd.target_pan_cdeg = (int32_t)lroundf(strtof(a_pan, nullptr) * 100.0f);
    cmd.target_tilt_cdeg = (int32_t)lroundf(strtof(a_tilt, nullptr) * 100.0f);
    cmd.settle_ms = 0u;

    OwlGimbalStatus st = OwlGimbalCommandMove(&ctrl, &cmd, now);
    applyOutputs();
    if (st == OWL_GIMBAL_OK) {
      Serial.printf("OK MOVE dur_ms=%lu\n", (unsigned long)ctrl.move_duration_ms);
    } else {
      Serial.printf("ERR MOVE code=%d\n", (int)st);
    }
    return;
  }
  if (strcmp(tok, "STEP") == 0) {
    char *a_axis = strtok(nullptr, " \t");
    char *a_delta = strtok(nullptr, " \t");
    if (!a_axis || !a_delta) {
      Serial.println("ERR STEP args");
      return;
    }
    int32_t delta = (int32_t)lroundf(strtof(a_delta, nullptr) * 100.0f);
    if (delta < -OWL_GIMBAL_STEP_MAX_CDEG || delta > OWL_GIMBAL_STEP_MAX_CDEG) {
      Serial.println("ERR STEP exceeds 5.0 deg");
      return;
    }
    OwlGimbalMoveCmd cmd = {};
    cmd.session_id = 1u;
    cmd.scan_id = 0u;
    cmd.point_id = 0u;
    cmd.seq = step_seq++;
    cmd.cal_id = ctrl.cal.cal_id;
    cmd.target_pan_cdeg = ctrl.current_pan_cdeg;
    cmd.target_tilt_cdeg = ctrl.current_tilt_cdeg;
    if (strcmp(a_axis, "pan") == 0) {
      cmd.target_pan_cdeg += delta;
    } else if (strcmp(a_axis, "tilt") == 0) {
      cmd.target_tilt_cdeg += delta;
    } else {
      Serial.println("ERR STEP axis");
      return;
    }
    OwlGimbalStatus st = OwlGimbalCommandMove(&ctrl, &cmd, now);
    applyOutputs();
    if (st == OWL_GIMBAL_OK) {
      Serial.printf("OK STEP pan_cdeg=%ld tilt_cdeg=%ld\n",
                    (long)cmd.target_pan_cdeg, (long)cmd.target_tilt_cdeg);
    } else {
      Serial.printf("ERR STEP code=%d\n", (int)st);
    }
    return;
  }

  Serial.printf("ERR UNKNOWN %s\n", tok);
}

void setup() {
  Serial.begin(115200);
  /* Safe initialization: deassert TFT CS and keep servos detached until calibrated MOVE. */
  pinMode(OWL_GIMBAL_PIN_TFT_CS, OUTPUT);
  digitalWrite(OWL_GIMBAL_PIN_TFT_CS, HIGH);

  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);

  OwlGimbalInit(&ctrl, millis());
  last_loop_ms = millis();
  Serial.println("[Thermo_Owl] ESP32 gimbal control ready (uncalibrated, PWM disabled)");
  printHelp();
}

void loop() {
  while (Serial.available() > 0) {
    char c = (char)Serial.read();
    if (c == '\r' || c == '\n') {
      if (cmd_len > 0) {
        cmd_buf[cmd_len] = '\0';
        handleCommand(cmd_buf);
        cmd_len = 0;
      }
    } else if (cmd_len + 1 < sizeof(cmd_buf)) {
      cmd_buf[cmd_len++] = c;
    }
  }

  uint32_t now = millis();
  uint32_t period = ctrl.calibrated ? ctrl.cal.update_period_ms : OWL_GIMBAL_DEFAULT_PERIOD_MS;
  if ((uint32_t)(now - last_loop_ms) >= period) {
    last_loop_ms = now;
    OwlGimbalSettled settled = {};
    int did_settle = OwlGimbalTick(&ctrl, now, &settled);
    applyOutputs();
    if (did_settle) {
      Serial.printf("SETTLED scan_id=%lu point_id=%lu seq=%lu pan_cdeg=%ld tilt_cdeg=%ld est=%u\n",
                    (unsigned long)settled.scan_id,
                    (unsigned long)settled.point_id,
                    (unsigned long)settled.seq,
                    (long)settled.pan_cdeg,
                    (long)settled.tilt_cdeg,
                    (unsigned)settled.estimated_settled);
    }
  }
}

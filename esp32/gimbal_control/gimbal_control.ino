#include <Arduino.h>
#include <ESP32Servo.h>

#include "gimbal_cli.h"
#include "gimbal_config.h"
#include "gimbal_controller.h"

static Servo pan_servo;
static Servo tilt_servo;
static OwlGimbalController ctrl;
static OwlGimbalCli cli;
static bool servos_attached = false;
static uint32_t last_loop_ms = 0;
static char reply_buf[192];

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

void setup() {
  Serial.begin(115200);
  /* Safe initialization: deassert TFT CS and keep servos detached until explicitly armed. */
  pinMode(OWL_GIMBAL_PIN_TFT_CS, OUTPUT);
  digitalWrite(OWL_GIMBAL_PIN_TFT_CS, HIGH);

  ESP32PWM::allocateTimer(0);
  ESP32PWM::allocateTimer(1);

  OwlGimbalInit(&ctrl, millis());
  OwlGimbalCliInit(&cli);
  last_loop_ms = millis();
  Serial.println("[Thermo_Owl] ESP32 gimbal control ready (UNCONFIGURED, disarmed, PWM disabled)");
  Serial.println("Type HELP for commands.");
}

void loop() {
  /* Bound serial parsing per loop iteration so flooding cannot starve watchdog checks. */
  size_t budget = OWL_GIMBAL_SERIAL_BUDGET_BYTES;
  while (budget > 0 && Serial.available() > 0) {
    char c = (char)Serial.read();
    --budget;
    if (OwlGimbalCliFeed(&cli, &ctrl, c, millis(), reply_buf, sizeof(reply_buf))) {
      applyOutputs();
      Serial.println(reply_buf);
    }
  }

  uint32_t now = millis();
  uint32_t period = (ctrl.mode != OWL_GIMBAL_MODE_UNCONFIGURED)
                        ? ctrl.cal.update_period_ms
                        : OWL_GIMBAL_DEFAULT_PERIOD_MS;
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

#ifndef OWL_ESP32_GIMBAL_CONFIG_H
#define OWL_ESP32_GIMBAL_CONFIG_H

/*
 * Default safe GPIO assignments for ESP32 dual-axis SG90 gimbal.
 * Avoids TFT SPI pins (5, 16, 17, 18, 19, 23) and boot strapping issues.
 */
#ifndef OWL_GIMBAL_PIN_PAN
#define OWL_GIMBAL_PIN_PAN 13
#endif

#ifndef OWL_GIMBAL_PIN_TILT
#define OWL_GIMBAL_PIN_TILT 14
#endif

#ifndef OWL_GIMBAL_PIN_TFT_CS
#define OWL_GIMBAL_PIN_TFT_CS 5
#endif

#ifndef OWL_GIMBAL_PWM_HZ
#define OWL_GIMBAL_PWM_HZ 50
#endif

/* 0 = detach PWM on boot/STOP/timeout (release torque, safer against stall).
 * 1 = hold last commanded pulse width. */
#ifndef OWL_GIMBAL_SAFE_HOLD
#define OWL_GIMBAL_SAFE_HOLD 0
#endif

/* Conservative reference calibration values for bench testing only.
 * Always verify mechanical clearance and endpoints with small STEP commands. */
#define OWL_GIMBAL_DEFAULT_CENTER_US 1500u
#define OWL_GIMBAL_DEFAULT_MIN_US 1000u
#define OWL_GIMBAL_DEFAULT_MAX_US 2000u
#define OWL_GIMBAL_DEFAULT_US_PER_100DEG 1000u
#define OWL_GIMBAL_DEFAULT_SPEED_CDEG_S 9000u
#define OWL_GIMBAL_DEFAULT_ACCEL_CDEG_S2 18000u
#define OWL_GIMBAL_DEFAULT_PERIOD_MS 20u
#define OWL_GIMBAL_DEFAULT_SETTLE_MS 250u
#define OWL_GIMBAL_DEFAULT_WATCHDOG_MS 5000u
#define OWL_GIMBAL_STEP_MAX_CDEG 500 /* 5.00 deg max single STEP command */

#endif

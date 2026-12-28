#ifndef OWL_GIMBAL_CONTROLLER_H
#define OWL_GIMBAL_CONTROLLER_H

#include <stdint.h>

#define OWL_GIMBAL_HARD_MIN_US 500u
#define OWL_GIMBAL_HARD_MAX_US 2500u

typedef enum {
    OWL_GIMBAL_OK = 0,
    OWL_GIMBAL_ERR_INVALID_ARG = -1,
    OWL_GIMBAL_ERR_UNCALIBRATED = -2,
    OWL_GIMBAL_ERR_CAL_MISMATCH = -3,
    OWL_GIMBAL_ERR_OUT_OF_LIMITS = -4,
    OWL_GIMBAL_ERR_BUSY = -5,
    OWL_GIMBAL_ERR_DUPLICATE = -6,
    OWL_GIMBAL_ERR_CANCELLED = -7,
} OwlGimbalStatus;

typedef enum {
    OWL_GIMBAL_STATE_IDLE = 0,
    OWL_GIMBAL_STATE_MOVING = 1,
    OWL_GIMBAL_STATE_SETTLING = 2,
    OWL_GIMBAL_STATE_SETTLED = 3,
    OWL_GIMBAL_STATE_STOPPED = 4,
    OWL_GIMBAL_STATE_FAULT_TIMEOUT = 5,
} OwlGimbalState;

typedef struct {
    int32_t min_cdeg;
    int32_t max_cdeg;
    uint16_t center_us;
    uint16_t min_us;
    uint16_t max_us;
    uint16_t us_per_100deg;
    int8_t direction; /* +1 or -1 */
} OwlAxisCalibration;

typedef struct {
    uint32_t cal_id; /* Must be non-zero */
    OwlAxisCalibration pan;
    OwlAxisCalibration tilt;
    uint32_t max_speed_cdeg_s;
    uint32_t max_accel_cdeg_s2;
    uint32_t update_period_ms;
    uint32_t default_settle_ms;
    uint32_t watchdog_timeout_ms; /* 0 disables watchdog */
} OwlGimbalCalibration;

typedef struct {
    uint32_t session_id;
    uint32_t seq;
    uint32_t scan_id;
    uint32_t point_id;
    uint32_t cal_id;
    int32_t target_pan_cdeg;
    int32_t target_tilt_cdeg;
    uint32_t settle_ms; /* 0 uses calibration default_settle_ms */
} OwlGimbalMoveCmd;

typedef struct {
    uint32_t scan_id;
    uint32_t point_id;
    uint32_t seq;
    int32_t pan_cdeg;
    int32_t tilt_cdeg;
    uint8_t estimated_settled;
} OwlGimbalSettled;

typedef struct {
    OwlGimbalState state;
    uint8_t calibrated;
    uint8_t pwm_enabled;
    uint8_t has_last_cmd;
    uint8_t has_cancelled_scan;

    OwlGimbalCalibration cal;

    uint32_t last_session_id;
    uint32_t last_seq;
    uint32_t active_scan_id;
    uint32_t active_point_id;
    uint32_t active_seq;
    uint32_t cancelled_scan_id;

    int32_t start_pan_cdeg;
    int32_t start_tilt_cdeg;
    int32_t target_pan_cdeg;
    int32_t target_tilt_cdeg;
    int32_t current_pan_cdeg;
    int32_t current_tilt_cdeg;

    uint16_t pan_us;
    uint16_t tilt_us;

    uint32_t move_start_ms;
    uint32_t move_duration_ms;
    uint32_t settle_start_ms;
    uint32_t settle_duration_ms;
    uint32_t last_tick_ms;
    uint32_t last_heartbeat_ms;
} OwlGimbalController;

#ifdef __cplusplus
extern "C" {
#endif

void OwlGimbalInit(OwlGimbalController *ctrl, uint32_t now_ms);
OwlGimbalStatus OwlGimbalSetCalibration(OwlGimbalController *ctrl,
                                        const OwlGimbalCalibration *cal,
                                        uint32_t now_ms);
OwlGimbalStatus OwlGimbalCommandMove(OwlGimbalController *ctrl,
                                     const OwlGimbalMoveCmd *cmd,
                                     uint32_t now_ms);
/* Returns 1 if a new SETTLED event was written to out_settled, otherwise 0. */
int OwlGimbalTick(OwlGimbalController *ctrl, uint32_t now_ms,
                  OwlGimbalSettled *out_settled);
void OwlGimbalStop(OwlGimbalController *ctrl, uint32_t scan_id, uint32_t now_ms);
void OwlGimbalHeartbeat(OwlGimbalController *ctrl, uint32_t now_ms);
int OwlGimbalAngleToPulse(const OwlAxisCalibration *axis, int32_t cdeg,
                          uint16_t *out_us);

#ifdef __cplusplus
}
#endif

#endif

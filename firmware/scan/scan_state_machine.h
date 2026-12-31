#ifndef OWL_SCAN_STATE_MACHINE_H
#define OWL_SCAN_STATE_MACHINE_H

#include <stdint.h>
#include "sample.h"

#define OWL_SCAN_MAX_TARGETS         64u
#define OWL_SCAN_CANCEL_HISTORY_CAP  16u
#define OWL_SCAN_DEFAULT_MAX_RETRIES 2u

typedef enum {
    OWL_SCAN_OK = 0,
    OWL_SCAN_ERR_INVALID_ARG = -1,
    OWL_SCAN_ERR_UNCALIBRATED = -2,
    OWL_SCAN_ERR_BUSY = -3,
    OWL_SCAN_ERR_CANCELLED = -4,
    OWL_SCAN_ERR_NO_REACHABLE = -5,
    OWL_SCAN_ERR_TOO_MANY_TARGETS = -6,
    OWL_SCAN_ERR_FAULT_LOCKED = -7,
    OWL_SCAN_ERR_STALE_SCAN_ID = -8,
} OwlScanStatus;

typedef enum {
    OWL_SCAN_STATE_IDLE = 0,
    OWL_SCAN_STATE_MOVING = 1,
    OWL_SCAN_STATE_SETTLING = 2,
    OWL_SCAN_STATE_MEASURING = 3,
    OWL_SCAN_STATE_COMPLETED = 4,
    OWL_SCAN_STATE_CANCELLED = 5,
    OWL_SCAN_STATE_FAULT = 6,
    OWL_SCAN_STATE_STOPPING = 7,
} OwlScanState;

typedef enum {
    OWL_SCAN_ACTION_NONE = 0,
    OWL_SCAN_ACTION_MOVE = 1,
    OWL_SCAN_ACTION_MEASURE = 2,
    OWL_SCAN_ACTION_STOP = 3,
    OWL_SCAN_ACTION_COMMIT_POINT = 4,
} OwlScanActionKind;

typedef struct {
    uint32_t point_id;
    double x_mm;
    double y_mm;
    double footprint_len_mm;
    int32_t pan_cdeg;
    int32_t tilt_cdeg;
    uint8_t reachable;
} OwlScanTarget;

typedef struct {
    uint32_t cal_id;
    uint8_t calibrated;
    uint32_t move_timeout_ms;
    uint32_t extra_settle_ms;
    uint32_t measure_timeout_ms;
    uint32_t stop_timeout_ms; /* 0 defaults to 1000ms */
    uint32_t budget_ms; /* 0 = unlimited */
    uint32_t expected_boot_id; /* 0 disables boot_id check */
    int32_t min_temp_centi_c; /* 0/0 defaults to [-5000, 15000] */
    int32_t max_temp_centi_c;
    uint8_t max_retries;
    uint8_t max_consecutive_move_timeouts;
} OwlScanConfig;

typedef struct {
    uint32_t scan_id;
    uint32_t point_id;
    uint32_t cal_id;
    uint32_t req_gen;
    int32_t pan_cdeg;
    int32_t tilt_cdeg;
} OwlScanMoveReq;

typedef struct {
    uint32_t scan_id;
    uint32_t point_id;
    uint32_t req_gen;
    uint8_t attempt;
    uint32_t min_sample_time_ms;
} OwlScanMeasureReq;

typedef struct {
    uint32_t scan_id;
    uint32_t point_id;
    double x_mm;
    double y_mm;
    int32_t pan_cdeg;
    int32_t tilt_cdeg;
    int32_t temp_centi_c;
    uint32_t t_mono_ms;
    uint8_t attempt;
    uint8_t valid;
} OwlScanPointResult;

typedef struct {
    OwlScanActionKind kind;
    uint8_t has_point_result;
    OwlScanMoveReq move_req;
    OwlScanMeasureReq measure_req;
    uint32_t stop_scan_id;
    uint32_t stop_req_gen;
    OwlScanPointResult point_result;
} OwlScanAction;

typedef struct {
    OwlScanState state;
    OwlScanState stop_target_state;
    OwlScanConfig cfg;

    uint32_t active_scan_id;
    uint32_t max_used_scan_id;
    uint32_t pending_stop_gen;
    uint32_t req_gen;
    uint32_t scan_start_ms;
    uint32_t stage_start_ms;
    uint32_t active_min_sample_ms;

    OwlScanTarget targets[OWL_SCAN_MAX_TARGETS];
    uint32_t target_count;
    uint32_t current_index;
    uint32_t reachable_count;

    uint8_t current_attempt;
    uint8_t consecutive_move_timeouts;
    uint8_t budget_expired;
    uint8_t fault_locked;
    uint8_t stop_ack_pending;

    uint32_t measured_count;
    uint32_t missed_count;
    uint32_t skipped_unreachable;
    uint32_t late_settled_dropped;
    uint32_t late_sample_dropped;
    uint32_t late_stop_ack_dropped;
    uint32_t stale_sample_rejected;

    uint32_t cancelled_scans[OWL_SCAN_CANCEL_HISTORY_CAP];
    uint8_t cancelled_count;
    uint32_t cancelled_scan_floor;
} OwlScanStateMachine;

#ifdef __cplusplus
extern "C" {
#endif

void OwlScanInit(OwlScanStateMachine *sm);

OwlScanStatus OwlScanStart(OwlScanStateMachine *sm,
                           uint32_t scan_id,
                           const OwlScanConfig *cfg,
                           const OwlScanTarget *targets,
                           uint32_t target_count,
                           uint32_t now_ms,
                           OwlScanAction *out_action);

OwlScanStatus OwlScanOnGimbalSettled(OwlScanStateMachine *sm,
                                     uint32_t scan_id,
                                     uint32_t point_id,
                                     uint32_t req_gen,
                                     uint32_t now_ms,
                                     OwlScanAction *out_action);

OwlScanStatus OwlScanOnSurfaceSample(OwlScanStateMachine *sm,
                                     uint32_t scan_id,
                                     uint32_t point_id,
                                     uint32_t req_gen,
                                     const OwlSample *sample,
                                     uint32_t now_ms,
                                     OwlScanAction *out_action);

OwlScanStatus OwlScanTick(OwlScanStateMachine *sm,
                          uint32_t now_ms,
                          OwlScanAction *out_action);

OwlScanStatus OwlScanStop(OwlScanStateMachine *sm,
                          uint32_t now_ms,
                          OwlScanAction *out_action);

OwlScanStatus OwlScanOnStopAck(OwlScanStateMachine *sm,
                               uint32_t scan_id,
                               uint32_t stop_req_gen,
                               uint32_t now_ms,
                               OwlScanAction *out_action);

OwlScanStatus OwlScanClearFault(OwlScanStateMachine *sm,
                                uint32_t verified_cal_id,
                                uint8_t stop_confirmed_externally);

double OwlScanCoverageRatio(const OwlScanStateMachine *sm);

#ifdef __cplusplus
}
#endif

#endif

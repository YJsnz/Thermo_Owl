#ifndef OWL_INPUT_DISPATCH_H
#define OWL_INPUT_DISPATCH_H

#include "input_task.h"

/* Identifiers are opaque local tokens supplied by the owner of the scan. */
typedef struct {
    uint32_t session, generation, calibration;
    bool active, calibrated, start_allowed;
} OwlScanSnapshot;

typedef struct {
    OwlScanSnapshot target;
    uint32_t time_ms;
} OwlControlRequest;

/* Nonblocking, copy before returning. true acknowledges delivery only.
 * STOP also returns true for a confirmed obsolete or ended target (no-op).
 * If ownership is uncertain and delivery failed, return false to retry.
 * STOP_SENT ends retries. Report execution, failure or discard separately. */
typedef struct {
    void *ctx;
    bool (*stop)(void *, OwlControlRequest);
    bool (*start)(void *, OwlControlRequest);
    bool (*oled)(void *, OwlOledRequest, bool need_calibration);
    bool (*tft)(void *, OwlMapLayer);
} OwlInputPorts;

typedef struct {
    OwlInputState keys;
    OwlScanSnapshot first, active;
    OwlControlRequest stop;
    OwlOledRequest oled;
    OwlMapLayer layer;
    bool tracking, saw_active, block_start, stop_pending;
    bool oled_pending, tft_pending, need_calibration;
} OwlInputDispatch;

typedef enum {
    OWL_DISPATCH_IDLE, OWL_DISPATCH_DISPLAY, OWL_DISPATCH_STOP_PENDING,
    OWL_DISPATCH_STOP_SENT, OWL_DISPATCH_START_SENT, OWL_DISPATCH_START_REJECTED
} OwlDispatchResult;

void OwlDispatchInit(OwlInputDispatch *d);
OwlDispatchResult OwlDispatchPoll(OwlInputDispatch *d, const OwlInputPorts *ports,
                                  uint32_t now_ms, bool read_ok, unsigned mask,
                                  OwlScanSnapshot scan);

#endif

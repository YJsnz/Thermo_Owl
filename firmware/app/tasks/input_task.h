#ifndef OWL_INPUT_TASK_H
#define OWL_INPUT_TASK_H

#include <stdbool.h>
#include <stdint.h>
#include "buttons.h"
#include "button_debounce.h"

#define OWL_INPUT_POLL_MS 10u
#define OWL_LONG_MS 800u
#define OWL_OLED_PAGE_COUNT 4u

typedef enum { OWL_TEMP_PAGE, OWL_RH_PAGE, OWL_LUX_PAGE, OWL_DIAG_PAGE } OwlOledPage;
typedef enum { OWL_HEAT, OWL_CONTOURS, OWL_DIFFERENCE, OWL_CONFIDENCE, OWL_RISK } OwlMapLayer;
typedef enum {
    OWL_INPUT_NONE, OWL_OLED_REQUEST, OWL_TFT_REQUEST, OWL_HOME,
    OWL_NEED_CALIBRATION, OWL_START_REQUEST, OWL_STOP_REQUEST
} OwlInputAction;

typedef struct {
    OwlOledPage page;
    uint32_t window_seconds;
} OwlOledRequest;

typedef struct {
    OwlInputAction action;
    OwlOledRequest oled;
    OwlMapLayer layer;
    uint32_t time_ms;
} OwlInputEvent;

typedef struct {
    OwlButtonDebounce f1, f2;
    uint32_t started_ms, last_ms;
    unsigned int gesture, window, idle_count;
    OwlOledPage page;
    OwlMapLayer layer;
    bool f2_saw_active, f2_saw_uncalibrated;
    bool inhibited, sampled;
} OwlInputState;

void OwlInputInit(OwlInputState *state);
/* Call from InputTask, never from a GPIO ISR. A failed read invalidates the gesture. */
OwlInputEvent OwlInputPoll(OwlInputState *state, uint32_t now_ms, bool read_ok,
                           unsigned int mask, bool calibrated, bool scan_active);
#endif

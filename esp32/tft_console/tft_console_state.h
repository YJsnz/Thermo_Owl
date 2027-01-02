#ifndef OWL_TFT_CONSOLE_STATE_H
#define OWL_TFT_CONSOLE_STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OWL_CONSOLE_UART_TIMEOUT_MS 5000u
#define OWL_CONSOLE_LAYER_COUNT     5u

typedef enum {
    OWL_TFT_MODE_STANDBY = 0,
    OWL_TFT_MODE_HEATMAP = 1
} OwlTftConsoleMode;

typedef struct {
    OwlTftConsoleMode mode;
    uint8_t layer;
    uint8_t ir_valid;
    int32_t ir_centi_c;
    uint8_t env_valid;
    int32_t air_centi_c;
    int32_t rh_percent;
    uint32_t lux;
    int16_t pan_deci_deg;
    int16_t tilt_deci_deg;
    uint8_t calibrated;
    uint32_t cal_id;
    uint8_t scan_active;
    uint8_t scan_progress_pct;
    uint8_t has_field;
    int32_t max_centi_c;
    int32_t min_centi_c;
    uint8_t coverage_pct;
    uint8_t uart_seen;
    uint8_t uart_online;
    uint32_t last_uart_ms;
} OwlTftConsoleState;

void OwlTftConsoleInit(OwlTftConsoleState *st);
void OwlTftConsoleUpdateIr(OwlTftConsoleState *st, uint8_t valid, int32_t centi_c);
void OwlTftConsoleUpdateEnv(OwlTftConsoleState *st, uint32_t now_ms,
                            int32_t air_centi_c, int32_t rh_percent, uint32_t lux);
void OwlTftConsoleUpdateGimbal(OwlTftConsoleState *st,
                               int16_t pan_deci_deg, int16_t tilt_deci_deg);
void OwlTftConsoleSetCalibration(OwlTftConsoleState *st, uint8_t calibrated, uint32_t cal_id);
bool OwlTftConsoleSetLayer(OwlTftConsoleState *st, uint8_t layer);
void OwlTftConsoleNextLayer(OwlTftConsoleState *st);
bool OwlTftConsoleRequestStart(OwlTftConsoleState *st);
void OwlTftConsoleStop(OwlTftConsoleState *st);
void OwlTftConsoleOnFieldReady(OwlTftConsoleState *st,
                               int32_t max_centi_c, int32_t min_centi_c,
                               uint8_t coverage_pct, uint8_t progress_pct);
void OwlTftConsoleReturnStandby(OwlTftConsoleState *st);
void OwlTftConsoleTick(OwlTftConsoleState *st, uint32_t now_ms);
const char *OwlTftConsoleBanner(const OwlTftConsoleState *st);
const char *OwlTftConsoleLayerName(uint8_t layer);
void OwlTftConsoleFormatCentiC(int32_t centi_c, uint8_t valid, char *out, size_t out_sz);

#ifdef __cplusplus
}
#endif

#endif /* OWL_TFT_CONSOLE_STATE_H */

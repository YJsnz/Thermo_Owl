#ifndef OWL_TFT_CONSOLE_STATE_H
#define OWL_TFT_CONSOLE_STATE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "field_grid.h"

#ifdef __cplusplus
extern "C" {
#endif

#define OWL_CONSOLE_UART_TIMEOUT_MS   5000u
#define OWL_CONSOLE_LAYER_COUNT       5u
#define OWL_CONSOLE_FULL_TILE_WIDTH   480u
#define OWL_CONSOLE_MAP_WIDTH         384u
#define OWL_CONSOLE_TEMP_MIN_CENTI_C  (-5000)
#define OWL_CONSOLE_TEMP_MAX_CENTI_C  (12500)
#define OWL_CONSOLE_RH_MAX_PCT        100
#define OWL_CONSOLE_LUX_MAX           100000u
#define OWL_CONSOLE_LINE_MAX          128u

typedef struct {
    char buf[OWL_CONSOLE_LINE_MAX];
    size_t len;
    uint8_t saw_cr;
    uint8_t discard;
} OwlTftLineFramer;

typedef enum {
    OWL_TFT_MODE_STANDBY = 0,
    OWL_TFT_MODE_HEATMAP = 1
} OwlTftConsoleMode;

typedef enum {
    OWL_CMD_NONE = 0,
    OWL_CMD_REJECTED,
    OWL_CMD_PONG_REPLY,
    OWL_CMD_REDRAW,
    OWL_CMD_RUN_DEMO
} OwlTftCmdAction;

typedef struct {
    uint16_t valid_points;
    uint16_t covered_cells;
    uint8_t coverage_pct;
    uint8_t sample_progress_pct;
    int32_t min_centi_c;
    int32_t max_centi_c;
    uint8_t has_valid_points;
    uint8_t is_simulated;
    uint8_t has_cells;
} OwlTftFieldStats;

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
    uint8_t sample_progress_pct;
    uint8_t has_field;
    uint8_t is_simulated;
    uint8_t has_cells;
    int32_t max_centi_c;
    int32_t min_centi_c;
    uint8_t coverage_pct;
    uint8_t uart_seen;
    uint8_t uart_online;
    uint32_t last_uart_ms;
    uint32_t last_env_ms;
    uint8_t env_from_uart2;
} OwlTftConsoleState;

void OwlTftLineFramerInit(OwlTftLineFramer *f);
/* Feed one raw byte; returns true when a complete, valid NUL-terminated line is ready in f->buf. */
bool OwlTftLineFramerFeed(OwlTftLineFramer *f, uint8_t byte);

void OwlTftConsoleInit(OwlTftConsoleState *st);
void OwlTftConsoleUpdateIr(OwlTftConsoleState *st, uint8_t valid, int32_t centi_c);
bool OwlTftConsoleUpdateEnv(OwlTftConsoleState *st, uint32_t now_ms,
                            int32_t air_centi_c, int32_t rh_percent, uint32_t lux,
                            bool from_uart2);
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
bool OwlTftConsoleComputeFieldStats(const OwlField *field, OwlTftFieldStats *out);
void OwlTftConsoleApplyFieldStats(OwlTftConsoleState *st, const OwlTftFieldStats *fs);
bool OwlTftExtractMapTile(const uint8_t *full_480_tile, unsigned rows,
                          uint8_t *out_384_tile, size_t out_cap);
OwlTftCmdAction OwlTftConsoleParseCommand(OwlTftConsoleState *st, const char *line,
                                          uint32_t now_ms, bool from_uart2,
                                          uint32_t *ping_seq_out);
void OwlTftConsoleReturnStandby(OwlTftConsoleState *st);
void OwlTftConsoleTick(OwlTftConsoleState *st, uint32_t now_ms);
const char *OwlTftConsoleBanner(const OwlTftConsoleState *st);
const char *OwlTftConsoleLayerName(uint8_t layer);
const char *OwlTftConsoleLayerLegend(const OwlTftConsoleState *st);
const char *OwlTftConsoleEnvLabel(const OwlTftConsoleState *st);
void OwlTftConsoleFormatCentiC(int32_t centi_c, uint8_t valid, char *out, size_t out_sz);

#ifdef __cplusplus
}
#endif

#endif /* OWL_TFT_CONSOLE_STATE_H */

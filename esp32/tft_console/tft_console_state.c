#include "tft_console_state.h"
#include <stdio.h>
#include <string.h>

void OwlTftConsoleInit(OwlTftConsoleState *st)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->mode = OWL_TFT_MODE_STANDBY;
}

void OwlTftConsoleUpdateIr(OwlTftConsoleState *st, uint8_t valid, int32_t centi_c)
{
    if (!st) return;
    st->ir_valid = valid ? 1u : 0u;
    st->ir_centi_c = valid ? centi_c : 0;
}

void OwlTftConsoleUpdateEnv(OwlTftConsoleState *st, uint32_t now_ms,
                            int32_t air_centi_c, int32_t rh_percent, uint32_t lux)
{
    if (!st) return;
    st->env_valid = 1u;
    st->air_centi_c = air_centi_c;
    st->rh_percent = rh_percent;
    st->lux = lux;
    st->uart_seen = 1u;
    st->uart_online = 1u;
    st->last_uart_ms = now_ms;
}

void OwlTftConsoleUpdateGimbal(OwlTftConsoleState *st,
                               int16_t pan_deci_deg, int16_t tilt_deci_deg)
{
    if (!st) return;
    st->pan_deci_deg = pan_deci_deg;
    st->tilt_deci_deg = tilt_deci_deg;
}

void OwlTftConsoleSetCalibration(OwlTftConsoleState *st, uint8_t calibrated, uint32_t cal_id)
{
    if (!st) return;
    st->calibrated = calibrated ? 1u : 0u;
    st->cal_id = calibrated ? cal_id : 0u;
}

bool OwlTftConsoleSetLayer(OwlTftConsoleState *st, uint8_t layer)
{
    if (!st || layer >= OWL_CONSOLE_LAYER_COUNT) return false;
    st->layer = layer;
    return true;
}

void OwlTftConsoleNextLayer(OwlTftConsoleState *st)
{
    if (!st) return;
    st->layer = (uint8_t)((st->layer + 1u) % OWL_CONSOLE_LAYER_COUNT);
}

bool OwlTftConsoleRequestStart(OwlTftConsoleState *st)
{
    if (!st || !st->calibrated) return false;
    st->scan_active = 1u;
    st->scan_progress_pct = 0u;
    st->mode = OWL_TFT_MODE_HEATMAP;
    return true;
}

void OwlTftConsoleStop(OwlTftConsoleState *st)
{
    if (!st) return;
    st->scan_active = 0u;
    if (!st->has_field) {
        st->mode = OWL_TFT_MODE_STANDBY;
    }
}

void OwlTftConsoleOnFieldReady(OwlTftConsoleState *st,
                               int32_t max_centi_c, int32_t min_centi_c,
                               uint8_t coverage_pct, uint8_t progress_pct)
{
    if (!st) return;
    st->has_field = 1u;
    st->max_centi_c = max_centi_c;
    st->min_centi_c = min_centi_c;
    st->coverage_pct = (coverage_pct > 100u) ? 100u : coverage_pct;
    st->scan_progress_pct = (progress_pct > 100u) ? 100u : progress_pct;
    st->mode = OWL_TFT_MODE_HEATMAP;
}

void OwlTftConsoleReturnStandby(OwlTftConsoleState *st)
{
    if (!st) return;
    st->mode = OWL_TFT_MODE_STANDBY;
}

void OwlTftConsoleTick(OwlTftConsoleState *st, uint32_t now_ms)
{
    if (!st || !st->uart_seen) return;
    st->uart_online = ((uint32_t)(now_ms - st->last_uart_ms) <= OWL_CONSOLE_UART_TIMEOUT_MS) ? 1u : 0u;
}

const char *OwlTftConsoleBanner(const OwlTftConsoleState *st)
{
    if (!st) return "UNCALIBRATED - SCAN LOCKED";
    if (st->scan_active) return "SCANNING - HOLD F2 TO STOP";
    if (!st->calibrated) return "UNCALIBRATED - SCAN LOCKED";
    return "CALIBRATED - HOLD F2 TO SCAN";
}

const char *OwlTftConsoleLayerName(uint8_t layer)
{
    static const char *const kNames[OWL_CONSOLE_LAYER_COUNT] = {
        "HEAT", "LINES", "DIFF", "CONF", "RISK"
    };
    if (layer >= OWL_CONSOLE_LAYER_COUNT) return "HEAT";
    return kNames[layer];
}

void OwlTftConsoleFormatCentiC(int32_t centi_c, uint8_t valid, char *out, size_t out_sz)
{
    if (!out || out_sz == 0u) return;
    if (!valid) {
        (void)snprintf(out, out_sz, "--.-C");
        return;
    }
    int32_t mag = (centi_c < 0) ? -centi_c : centi_c;
    int32_t tenths = (mag + 5) / 10;
    if (centi_c < 0 && tenths > 0) {
        (void)snprintf(out, out_sz, "-%d.%dC", (int)(tenths / 10), (int)(tenths % 10));
    } else {
        (void)snprintf(out, out_sz, "%d.%dC", (int)(tenths / 10), (int)(tenths % 10));
    }
}

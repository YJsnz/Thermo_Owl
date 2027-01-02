#include "tft_console_state.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool is_temp_valid(int32_t centi_c)
{
    return centi_c >= OWL_CONSOLE_TEMP_MIN_CENTI_C &&
           centi_c <= OWL_CONSOLE_TEMP_MAX_CENTI_C;
}

static const char *skip_spaces(const char *p)
{
    while (p && (*p == ' ' || *p == '\t')) p++;
    return p;
}

static const char *require_space(const char *p)
{
    if (!p || (*p != ' ' && *p != '\t')) return NULL;
    return skip_spaces(p);
}

static bool parse_u32_token(const char *s, uint32_t *out, const char **end_out)
{
    char *end = NULL;
    unsigned long v;
    if (!s || !out || (*s < '0' || *s > '9')) return false;
    errno = 0;
    v = strtoul(s, &end, 10);
    if (errno != 0 || end == s || v > (unsigned long)UINT32_MAX) return false;
    *out = (uint32_t)v;
    if (end_out) *end_out = end;
    return true;
}

static bool parse_centi_c_token(const char *s, int32_t *out, const char **end_out)
{
    const char *p = s;
    int neg = 0;
    int64_t whole = 0;
    int64_t frac = 0;
    int frac_digits = 0;
    int saw_digit = 0;
    if (!s || !out) return false;
    if (*p == '-') { neg = 1; p++; }
    else if (*p == '+') { p++; }
    while (*p >= '0' && *p <= '9') {
        saw_digit = 1;
        if (whole > 1000000) return false;
        whole = whole * 10 + (*p - '0');
        p++;
    }
    if (!saw_digit) return false;
    if (*p == '.') {
        p++;
        while (*p >= '0' && *p <= '9') {
            frac_digits++;
            if (frac_digits > 2) return false;
            frac = frac * 10 + (*p - '0');
            p++;
        }
        if (frac_digits == 0) return false;
        if (frac_digits == 1) frac *= 10;
    }
    int64_t val = whole * 100 + frac;
    if (neg) val = -val;
    if (val < OWL_CONSOLE_TEMP_MIN_CENTI_C || val > OWL_CONSOLE_TEMP_MAX_CENTI_C) {
        return false;
    }
    *out = (int32_t)val;
    if (end_out) *end_out = p;
    return true;
}

void OwlTftLineFramerInit(OwlTftLineFramer *f)
{
    if (!f) return;
    memset(f, 0, sizeof(*f));
}

bool OwlTftLineFramerFeed(OwlTftLineFramer *f, uint8_t byte)
{
    if (!f) return false;
    if (byte == '\n') {
        bool ok = (!f->discard && f->len > 0u);
        if (ok) {
            f->buf[f->len] = '\0';
        }
        f->len = 0u;
        f->saw_cr = 0u;
        f->discard = 0u;
        return ok;
    }
    if (f->saw_cr) {
        f->discard = 1u;
        return false;
    }
    if (byte == '\r') {
        f->saw_cr = 1u;
        return false;
    }
    if (f->discard) {
        return false;
    }
    if ((byte < 0x20u && byte != '\t') || byte >= 0x7Fu) {
        f->discard = 1u;
        f->len = 0u;
        return false;
    }
    if (f->len + 1u >= OWL_CONSOLE_LINE_MAX) {
        f->discard = 1u;
        f->len = 0u;
        return false;
    }
    f->buf[f->len++] = (char)byte;
    return false;
}

void OwlTftConsoleInit(OwlTftConsoleState *st)
{
    if (!st) return;
    memset(st, 0, sizeof(*st));
    st->mode = OWL_TFT_MODE_STANDBY;
}

void OwlTftConsoleUpdateIr(OwlTftConsoleState *st, uint8_t valid, int32_t centi_c)
{
    if (!st) return;
    if (valid && is_temp_valid(centi_c)) {
        st->ir_valid = 1u;
        st->ir_centi_c = centi_c;
    } else {
        st->ir_valid = 0u;
        st->ir_centi_c = 0;
    }
}

bool OwlTftConsoleUpdateEnv(OwlTftConsoleState *st, uint32_t now_ms,
                            int32_t air_centi_c, int32_t rh_percent, uint32_t lux,
                            bool from_uart2)
{
    if (!st) return false;
    if (!is_temp_valid(air_centi_c) ||
        rh_percent < 0 || rh_percent > OWL_CONSOLE_RH_MAX_PCT ||
        lux > OWL_CONSOLE_LUX_MAX) {
        return false;
    }
    st->env_valid = 1u;
    st->air_centi_c = air_centi_c;
    st->rh_percent = rh_percent;
    st->lux = lux;
    st->last_env_ms = now_ms;
    st->env_from_uart2 = from_uart2 ? 1u : 0u;
    if (from_uart2) {
        st->uart_seen = 1u;
        st->uart_online = 1u;
        st->last_uart_ms = now_ms;
    }
    return true;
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
    if (calibrated && cal_id > 0u) {
        st->calibrated = 1u;
        st->cal_id = cal_id;
    } else {
        st->calibrated = 0u;
        st->cal_id = 0u;
        st->scan_active = 0u;
        if (!st->has_field) {
            st->mode = OWL_TFT_MODE_STANDBY;
        }
    }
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
    st->has_field = 0u;
    st->is_simulated = 0u;
    st->has_cells = 0u;
    st->coverage_pct = 0u;
    st->min_centi_c = 0;
    st->max_centi_c = 0;
    st->scan_progress_pct = 0u;
    st->sample_progress_pct = 0u;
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
    st->sample_progress_pct = st->scan_progress_pct;
    st->mode = OWL_TFT_MODE_HEATMAP;
}

bool OwlTftConsoleComputeFieldStats(const OwlField *field, OwlTftFieldStats *out)
{
    if (!field || !out) return false;
    memset(out, 0, sizeof(*out));
    out->is_simulated = field->simulated ? 1u : 0u;
    out->has_cells = field->has_cells ? 1u : 0u;

    for (unsigned r = 0u; r < OWL_FIELD_ROWS; ++r) {
        for (unsigned c = 0u; c < OWL_FIELD_COLS; ++c) {
            unsigned idx = r * OWL_FIELD_COLS + c;
            if ((field->valid[idx / 8u] & (uint8_t)(1u << (idx % 8u))) == 0u) {
                continue;
            }
            int32_t v = (int32_t)field->centi_c[r][c];
            if (!out->has_valid_points) {
                out->min_centi_c = v;
                out->max_centi_c = v;
                out->has_valid_points = 1u;
            } else {
                if (v < out->min_centi_c) out->min_centi_c = v;
                if (v > out->max_centi_c) out->max_centi_c = v;
            }
            out->valid_points++;
        }
    }

    for (int r = 0; r < (int)OWL_FIELD_ROWS - 1; ++r) {
        for (int c = 0; c < (int)OWL_FIELD_COLS - 1; ++c) {
            if (OwlCellCovered(field, c, r)) {
                out->covered_cells++;
            }
        }
    }
    out->coverage_pct = (uint8_t)(((uint32_t)out->covered_cells * 100u) / (uint32_t)OWL_MAP_CELLS);
    if (field->total > 0u) {
        uint32_t p = ((uint32_t)field->done * 100u) / (uint32_t)field->total;
        out->sample_progress_pct = (p > 100u) ? 100u : (uint8_t)p;
    }
    return true;
}

void OwlTftConsoleApplyFieldStats(OwlTftConsoleState *st, const OwlTftFieldStats *fs)
{
    if (!st || !fs) return;
    st->has_field = fs->has_valid_points;
    st->is_simulated = fs->is_simulated;
    st->has_cells = fs->has_cells;
    st->min_centi_c = fs->min_centi_c;
    st->max_centi_c = fs->max_centi_c;
    st->coverage_pct = fs->coverage_pct > 100u ? 100u : fs->coverage_pct;
    st->sample_progress_pct = fs->sample_progress_pct > 100u ? 100u : fs->sample_progress_pct;
    st->scan_progress_pct = st->sample_progress_pct;
    if (fs->is_simulated) {
        st->scan_active = 0u;
    }
    st->mode = OWL_TFT_MODE_HEATMAP;
}

bool OwlTftExtractMapTile(const uint8_t *full_480_tile, unsigned rows,
                          uint8_t *out_384_tile, size_t out_cap)
{
    size_t src_stride = (size_t)OWL_CONSOLE_FULL_TILE_WIDTH * 2u;
    size_t dst_stride = (size_t)OWL_CONSOLE_MAP_WIDTH * 2u;
    if (!full_480_tile || !out_384_tile || rows == 0u) return false;
    if (out_cap < (size_t)rows * dst_stride) return false;
    for (unsigned r = 0u; r < rows; ++r) {
        memcpy(out_384_tile + (size_t)r * dst_stride,
               full_480_tile + (size_t)r * src_stride,
               dst_stride);
    }
    return true;
}

OwlTftCmdAction OwlTftConsoleParseCommand(OwlTftConsoleState *st, const char *line,
                                          uint32_t now_ms, bool from_uart2,
                                          uint32_t *ping_seq_out)
{
    if (!st || !line) return OWL_CMD_REJECTED;
    line = skip_spaces(line);
    if (*line == '\0') return OWL_CMD_NONE;

    if (strncmp(line, "PING ", 5) == 0) {
        uint32_t seq = 0u, rh = 0u, lux = 0u;
        int32_t temp_cc = 0;
        const char *p = skip_spaces(line + 5);
        if (!parse_u32_token(p, &seq, &p)) return OWL_CMD_REJECTED;
        p = require_space(p);
        if (!p || strncmp(p, "T=", 2) != 0 || !parse_centi_c_token(p + 2, &temp_cc, &p)) {
            return OWL_CMD_REJECTED;
        }
        p = require_space(p);
        if (!p || strncmp(p, "RH=", 3) != 0 || !parse_u32_token(p + 3, &rh, &p)) {
            return OWL_CMD_REJECTED;
        }
        p = require_space(p);
        if (!p || strncmp(p, "LUX=", 4) != 0 || !parse_u32_token(p + 4, &lux, &p)) {
            return OWL_CMD_REJECTED;
        }
        p = skip_spaces(p);
        if (*p != '\0') return OWL_CMD_REJECTED;
        if (!OwlTftConsoleUpdateEnv(st, now_ms, temp_cc, (int32_t)rh, lux, from_uart2)) {
            return OWL_CMD_REJECTED;
        }
        if (ping_seq_out) *ping_seq_out = seq;
        return from_uart2 ? OWL_CMD_PONG_REPLY : OWL_CMD_REDRAW;
    }

    if (strncmp(line, "LAYER ", 6) == 0) {
        uint32_t idx = 0u;
        const char *p = skip_spaces(line + 6);
        if (!parse_u32_token(p, &idx, &p) || *skip_spaces(p) != '\0' ||
            idx >= OWL_CONSOLE_LAYER_COUNT) {
            return OWL_CMD_REJECTED;
        }
        (void)OwlTftConsoleSetLayer(st, (uint8_t)idx);
        return OWL_CMD_REDRAW;
    }

    if (strncmp(line, "CAL ", 4) == 0) {
        uint32_t id = 0u;
        const char *p = skip_spaces(line + 4);
        if (!parse_u32_token(p, &id, &p) || *skip_spaces(p) != '\0' || id == 0u) {
            return OWL_CMD_REJECTED;
        }
        OwlTftConsoleSetCalibration(st, 1u, id);
        return OWL_CMD_REDRAW;
    }

    if (strcmp(line, "NEXT") == 0) {
        OwlTftConsoleNextLayer(st);
        return OWL_CMD_REDRAW;
    }
    if (strcmp(line, "UNCAL") == 0) {
        OwlTftConsoleSetCalibration(st, 0u, 0u);
        return OWL_CMD_REDRAW;
    }
    if (strcmp(line, "START") == 0) {
        (void)OwlTftConsoleRequestStart(st);
        return OWL_CMD_REDRAW;
    }
    if (strcmp(line, "STOP") == 0) {
        OwlTftConsoleStop(st);
        return OWL_CMD_REDRAW;
    }
    if (strcmp(line, "STANDBY") == 0) {
        OwlTftConsoleReturnStandby(st);
        return OWL_CMD_REDRAW;
    }
    if (strcmp(line, "DEMO") == 0) {
        return OWL_CMD_RUN_DEMO;
    }
    return OWL_CMD_REJECTED;
}

void OwlTftConsoleReturnStandby(OwlTftConsoleState *st)
{
    if (!st) return;
    st->mode = OWL_TFT_MODE_STANDBY;
}

void OwlTftConsoleTick(OwlTftConsoleState *st, uint32_t now_ms)
{
    if (!st) return;
    if (st->uart_seen) {
        int32_t dt = (int32_t)(now_ms - st->last_uart_ms);
        if (dt < 0 || (uint32_t)dt <= OWL_CONSOLE_UART_TIMEOUT_MS) {
            st->uart_online = 1u;
        } else {
            st->uart_online = 0u;
        }
    }
    if (st->env_valid) {
        int32_t edt = (int32_t)(now_ms - st->last_env_ms);
        if (edt >= 0 && (uint32_t)edt > OWL_CONSOLE_UART_TIMEOUT_MS) {
            st->env_valid = 0u;
        }
    }
}

const char *OwlTftConsoleBanner(const OwlTftConsoleState *st)
{
    if (!st) return "UNCALIBRATED - SCAN LOCKED";
    if (!st->calibrated) return "UNCALIBRATED - SCAN LOCKED";
    if (st->scan_active) return "SCANNING - HOLD F2 TO STOP";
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

const char *OwlTftConsoleLayerLegend(const OwlTftConsoleState *st)
{
    if (!st) return "20-32C";
    if (st->layer == 0u || st->layer == 1u) return "20-32C";
    if (!st->has_cells) return "NO DATA";
    if (st->layer == 2u) return "dT (C)";
    if (st->layer == 3u) return "0-100%";
    return "RISK";
}

const char *OwlTftConsoleEnvLabel(const OwlTftConsoleState *st)
{
    if (st && st->env_valid && !st->env_from_uart2) {
        return "AIR(TEST)";
    }
    return "AIR";
}

void OwlTftConsoleFormatCentiC(int32_t centi_c, uint8_t valid, char *out, size_t out_sz)
{
    if (!out || out_sz == 0u) return;
    if (!valid || !is_temp_valid(centi_c)) {
        (void)snprintf(out, out_sz, "--.-C");
        return;
    }
    int64_t mag = (centi_c < 0) ? -(int64_t)centi_c : (int64_t)centi_c;
    int64_t tenths = (mag + 5) / 10;
    if (centi_c < 0 && tenths > 0) {
        (void)snprintf(out, out_sz, "-%d.%dC", (int)(tenths / 10), (int)(tenths % 10));
    } else {
        (void)snprintf(out, out_sz, "%d.%dC", (int)(tenths / 10), (int)(tenths % 10));
    }
}

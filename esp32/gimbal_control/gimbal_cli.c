#include "gimbal_cli.h"

#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CLI_DEFAULT_CENTER_US 1500u
#define CLI_DEFAULT_MIN_US 1000u
#define CLI_DEFAULT_MAX_US 2000u
#define CLI_DEFAULT_US_PER_100DEG 1000u
#define CLI_DEFAULT_SPEED_CDEG_S 9000u
#define CLI_DEFAULT_ACCEL_CDEG_S2 18000u
#define CLI_DEFAULT_PERIOD_MS 20u
#define CLI_DEFAULT_SETTLE_MS 250u
#define CLI_DEFAULT_WATCHDOG_MS 5000u
#define CLI_STEP_MAX_CDEG 500

static const char *StateName(OwlGimbalState st)
{
    switch (st) {
        case OWL_GIMBAL_STATE_IDLE: return "IDLE";
        case OWL_GIMBAL_STATE_MOVING: return "MOVING";
        case OWL_GIMBAL_STATE_SETTLING: return "SETTLING";
        case OWL_GIMBAL_STATE_SETTLED: return "SETTLED";
        case OWL_GIMBAL_STATE_STOPPED: return "STOPPED";
        case OWL_GIMBAL_STATE_FAULT_TIMEOUT: return "FAULT_TIMEOUT";
        default: return "UNKNOWN";
    }
}

static const char *ModeName(OwlGimbalMode m)
{
    switch (m) {
        case OWL_GIMBAL_MODE_UNCONFIGURED: return "UNCONFIGURED";
        case OWL_GIMBAL_MODE_BENCH_REF: return "BENCH_REF";
        case OWL_GIMBAL_MODE_CALIBRATED: return "CALIBRATED";
        default: return "UNKNOWN";
    }
}

static int ParseU32Strict(const char *s, uint32_t *out)
{
    if (!s || !out || *s == '\0') return 0;
    for (const char *p = s; *p; ++p) {
        if (*p < '0' || *p > '9') return 0;
    }
    errno = 0;
    char *end = NULL;
    unsigned long v = strtoul(s, &end, 10);
    if (errno != 0 || end == s || *end != '\0' || v > 0xFFFFFFFFul) return 0;
    *out = (uint32_t)v;
    return 1;
}

static int ParseU16Strict(const char *s, uint16_t *out)
{
    uint32_t v = 0;
    if (!ParseU32Strict(s, &v) || v > 65535u) return 0;
    *out = (uint16_t)v;
    return 1;
}

static int ParseDirStrict(const char *s, int8_t *out)
{
    if (!s || !out) return 0;
    if (strcmp(s, "1") == 0 || strcmp(s, "+1") == 0) { *out = 1; return 1; }
    if (strcmp(s, "-1") == 0) { *out = -1; return 1; }
    return 0;
}

static int ParseAngleCdegStrict(const char *s, int32_t *out)
{
    if (!s || !out || *s == '\0') return 0;
    errno = 0;
    char *end = NULL;
    double v = strtod(s, &end);
    if (errno != 0 || end == s || *end != '\0') return 0;
    if (!isfinite(v) || v < -180.0 || v > 180.0) return 0;
    *out = (int32_t)llround(v * 100.0);
    return 1;
}

static int Tokenize(char *line, char *argv[], int max_args)
{
    int argc = 0;
    char *p = line;
    while (*p) {
        while (*p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        if (argc >= max_args) return -1;
        argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t') ++p;
        if (*p) *p++ = '\0';
    }
    return argc;
}

static void ExecuteLine(OwlGimbalCli *cli, OwlGimbalController *ctrl,
                        char *line, uint32_t now_ms,
                        char *reply, size_t cap)
{
    char *argv[16];
    int argc = Tokenize(line, argv, 16);
    if (argc < 0) {
        snprintf(reply, cap, "ERR SYNTAX too_many_args");
        return;
    }
    if (argc == 0) {
        reply[0] = '\0';
        return;
    }

    const char *cmd = argv[0];

    if (strcmp(cmd, "HELP") == 0 && argc == 1) {
        snprintf(reply, cap,
                 "CMDS: HELP | STATUS | BENCH pmin pmax tmin tmax | "
                 "CAL id pmin pmax pcen pdir tmin tmax tcen tdir VERIFIED | "
                 "ARM session_id | STEP pan|tilt deg | "
                 "MOVE session cal scan pt seq pan tilt | STOP [scan_id] | HB");
        return;
    }

    if (strcmp(cmd, "STATUS") == 0 && argc == 1) {
        snprintf(reply, cap,
                 "STATUS mode=%s state=%s cal=%u armed=%u pwm=%u pos_known=%u "
                 "session=%lu max_seq=%lu cal_id=%lu pan_cdeg=%ld pan_us=%u "
                 "tilt_cdeg=%ld tilt_us=%u",
                 ModeName(ctrl->mode),
                 StateName(ctrl->state),
                 (unsigned)ctrl->calibrated,
                 (unsigned)ctrl->armed,
                 (unsigned)ctrl->pwm_enabled,
                 (unsigned)ctrl->position_known,
                 (unsigned long)ctrl->active_session_id,
                 (unsigned long)ctrl->max_seq,
                 (unsigned long)ctrl->cal.cal_id,
                 (long)ctrl->current_pan_cdeg,
                 (unsigned)ctrl->pan_us,
                 (long)ctrl->current_tilt_cdeg,
                 (unsigned)ctrl->tilt_us);
        return;
    }

    if (strcmp(cmd, "HB") == 0 && argc == 1) {
        OwlGimbalHeartbeat(ctrl, now_ms);
        snprintf(reply, cap, "OK HB");
        return;
    }

    if (strcmp(cmd, "STOP") == 0 && (argc == 1 || argc == 2)) {
        uint32_t scan_id = 0;
        if (argc == 2 && !ParseU32Strict(argv[1], &scan_id)) {
            snprintf(reply, cap, "ERR STOP scan_id");
            return;
        }
        OwlGimbalStop(ctrl, scan_id, now_ms);
        snprintf(reply, cap, "OK STOP scan_id=%lu pwm=%u armed=%u",
                 (unsigned long)scan_id,
                 (unsigned)ctrl->pwm_enabled,
                 (unsigned)ctrl->armed);
        return;
    }

    if (strcmp(cmd, "BENCH") == 0 && argc == 5) {
        int32_t pmin = 0, pmax = 0, tmin = 0, tmax = 0;
        if (!ParseAngleCdegStrict(argv[1], &pmin) ||
            !ParseAngleCdegStrict(argv[2], &pmax) ||
            !ParseAngleCdegStrict(argv[3], &tmin) ||
            !ParseAngleCdegStrict(argv[4], &tmax)) {
            snprintf(reply, cap, "ERR BENCH args");
            return;
        }
        OwlGimbalCalibration ref;
        memset(&ref, 0, sizeof(ref));
        ref.cal_id = 1u;
        ref.pan.min_cdeg = pmin;
        ref.pan.max_cdeg = pmax;
        ref.pan.center_us = CLI_DEFAULT_CENTER_US;
        ref.pan.min_us = CLI_DEFAULT_MIN_US;
        ref.pan.max_us = CLI_DEFAULT_MAX_US;
        ref.pan.us_per_100deg = CLI_DEFAULT_US_PER_100DEG;
        ref.pan.direction = 1;
        ref.tilt.min_cdeg = tmin;
        ref.tilt.max_cdeg = tmax;
        ref.tilt.center_us = CLI_DEFAULT_CENTER_US;
        ref.tilt.min_us = CLI_DEFAULT_MIN_US;
        ref.tilt.max_us = CLI_DEFAULT_MAX_US;
        ref.tilt.us_per_100deg = CLI_DEFAULT_US_PER_100DEG;
        ref.tilt.direction = 1;
        ref.max_speed_cdeg_s = CLI_DEFAULT_SPEED_CDEG_S;
        ref.max_accel_cdeg_s2 = CLI_DEFAULT_ACCEL_CDEG_S2;
        ref.update_period_ms = CLI_DEFAULT_PERIOD_MS;
        ref.default_settle_ms = CLI_DEFAULT_SETTLE_MS;
        ref.watchdog_timeout_ms = CLI_DEFAULT_WATCHDOG_MS;
        ref.clearance_verified = 0;

        OwlGimbalStatus st = OwlGimbalSetBenchConfig(ctrl, &ref, now_ms);
        if (st == OWL_GIMBAL_OK) {
            snprintf(reply, cap, "OK BENCH mode=BENCH_REF scan_disabled=1");
        } else {
            snprintf(reply, cap, "ERR BENCH code=%d", (int)st);
        }
        return;
    }

    if (strcmp(cmd, "CAL") == 0 && argc == 11) {
        if (strcmp(argv[10], "VERIFIED") != 0) {
            snprintf(reply, cap, "ERR CAL requires VERIFIED");
            return;
        }
        uint32_t cal_id = 0;
        int32_t pmin = 0, pmax = 0, tmin = 0, tmax = 0;
        uint16_t pcen = 0, tcen = 0;
        int8_t pdir = 0, tdir = 0;
        if (!ParseU32Strict(argv[1], &cal_id) ||
            !ParseAngleCdegStrict(argv[2], &pmin) ||
            !ParseAngleCdegStrict(argv[3], &pmax) ||
            !ParseU16Strict(argv[4], &pcen) ||
            !ParseDirStrict(argv[5], &pdir) ||
            !ParseAngleCdegStrict(argv[6], &tmin) ||
            !ParseAngleCdegStrict(argv[7], &tmax) ||
            !ParseU16Strict(argv[8], &tcen) ||
            !ParseDirStrict(argv[9], &tdir)) {
            snprintf(reply, cap, "ERR CAL args");
            return;
        }
        OwlGimbalCalibration cal;
        memset(&cal, 0, sizeof(cal));
        cal.cal_id = cal_id;
        cal.pan.min_cdeg = pmin;
        cal.pan.max_cdeg = pmax;
        cal.pan.center_us = pcen;
        cal.pan.min_us = CLI_DEFAULT_MIN_US;
        cal.pan.max_us = CLI_DEFAULT_MAX_US;
        cal.pan.us_per_100deg = CLI_DEFAULT_US_PER_100DEG;
        cal.pan.direction = pdir;
        cal.tilt.min_cdeg = tmin;
        cal.tilt.max_cdeg = tmax;
        cal.tilt.center_us = tcen;
        cal.tilt.min_us = CLI_DEFAULT_MIN_US;
        cal.tilt.max_us = CLI_DEFAULT_MAX_US;
        cal.tilt.us_per_100deg = CLI_DEFAULT_US_PER_100DEG;
        cal.tilt.direction = tdir;
        cal.max_speed_cdeg_s = CLI_DEFAULT_SPEED_CDEG_S;
        cal.max_accel_cdeg_s2 = CLI_DEFAULT_ACCEL_CDEG_S2;
        cal.update_period_ms = CLI_DEFAULT_PERIOD_MS;
        cal.default_settle_ms = CLI_DEFAULT_SETTLE_MS;
        cal.watchdog_timeout_ms = CLI_DEFAULT_WATCHDOG_MS;
        cal.clearance_verified = 1;

        OwlGimbalStatus st = OwlGimbalSetCalibration(ctrl, &cal, now_ms);
        if (st == OWL_GIMBAL_OK) {
            snprintf(reply, cap, "OK CAL cal_id=%lu armed=0", (unsigned long)cal.cal_id);
        } else {
            snprintf(reply, cap, "ERR CAL code=%d", (int)st);
        }
        return;
    }

    if (strcmp(cmd, "ARM") == 0 && argc == 2) {
        uint32_t session_id = 0;
        if (!ParseU32Strict(argv[1], &session_id)) {
            snprintf(reply, cap, "ERR ARM session_id");
            return;
        }
        OwlGimbalStatus st = OwlGimbalBeginSession(ctrl, session_id, now_ms);
        if (st == OWL_GIMBAL_OK) {
            snprintf(reply, cap, "OK ARM session=%lu", (unsigned long)session_id);
        } else {
            snprintf(reply, cap, "ERR ARM code=%d", (int)st);
        }
        return;
    }

    if (strcmp(cmd, "STEP") == 0 && argc == 3) {
        int32_t delta = 0;
        if (!ParseAngleCdegStrict(argv[2], &delta)) {
            snprintf(reply, cap, "ERR STEP delta");
            return;
        }
        if (delta < -CLI_STEP_MAX_CDEG || delta > CLI_STEP_MAX_CDEG) {
            snprintf(reply, cap, "ERR STEP exceeds_5deg");
            return;
        }
        OwlGimbalMoveCmd m;
        memset(&m, 0, sizeof(m));
        m.session_id = ctrl->active_session_id;
        m.scan_id = 0u;
        m.point_id = 0u;
        m.seq = (cli->step_seq > ctrl->max_seq) ? cli->step_seq : (ctrl->max_seq + 1u);
        cli->step_seq = m.seq + 1u;
        m.cal_id = ctrl->cal.cal_id;
        m.target_pan_cdeg = ctrl->current_pan_cdeg;
        m.target_tilt_cdeg = ctrl->current_tilt_cdeg;
        if (strcmp(argv[1], "pan") == 0) {
            m.target_pan_cdeg += delta;
        } else if (strcmp(argv[1], "tilt") == 0) {
            m.target_tilt_cdeg += delta;
        } else {
            snprintf(reply, cap, "ERR STEP axis");
            return;
        }
        OwlGimbalStatus st = OwlGimbalCommandMove(ctrl, &m, now_ms);
        if (st == OWL_GIMBAL_OK) {
            snprintf(reply, cap, "OK STEP pan_cdeg=%ld tilt_cdeg=%ld",
                     (long)m.target_pan_cdeg, (long)m.target_tilt_cdeg);
        } else {
            snprintf(reply, cap, "ERR STEP code=%d", (int)st);
        }
        return;
    }

    if (strcmp(cmd, "MOVE") == 0 && argc == 8) {
        if (ctrl->mode == OWL_GIMBAL_MODE_BENCH_REF) {
            snprintf(reply, cap, "ERR MOVE bench_step_only");
            return;
        }
        uint32_t session_id = 0, cal_id = 0, scan_id = 0, point_id = 0, seq = 0;
        int32_t pan = 0, tilt = 0;
        if (!ParseU32Strict(argv[1], &session_id) ||
            !ParseU32Strict(argv[2], &cal_id) ||
            !ParseU32Strict(argv[3], &scan_id) ||
            !ParseU32Strict(argv[4], &point_id) ||
            !ParseU32Strict(argv[5], &seq) ||
            !ParseAngleCdegStrict(argv[6], &pan) ||
            !ParseAngleCdegStrict(argv[7], &tilt)) {
            snprintf(reply, cap, "ERR MOVE args");
            return;
        }
        OwlGimbalMoveCmd m;
        memset(&m, 0, sizeof(m));
        m.session_id = session_id;
        m.cal_id = cal_id;
        m.scan_id = scan_id;
        m.point_id = point_id;
        m.seq = seq;
        m.target_pan_cdeg = pan;
        m.target_tilt_cdeg = tilt;
        OwlGimbalStatus st = OwlGimbalCommandMove(ctrl, &m, now_ms);
        if (st == OWL_GIMBAL_OK) {
            snprintf(reply, cap, "OK MOVE dur_ms=%lu", (unsigned long)ctrl->move_duration_ms);
        } else {
            snprintf(reply, cap, "ERR MOVE code=%d", (int)st);
        }
        return;
    }

    snprintf(reply, cap, "ERR SYNTAX");
}

void OwlGimbalCliInit(OwlGimbalCli *cli)
{
    if (!cli) return;
    memset(cli, 0, sizeof(*cli));
    cli->step_seq = 1u;
}

int OwlGimbalCliFeed(OwlGimbalCli *cli, OwlGimbalController *ctrl,
                     char ch, uint32_t now_ms,
                     char *reply_buf, size_t reply_cap)
{
    if (!cli || !ctrl || !reply_buf || reply_cap == 0) return 0;

    if (ch == '\r' || ch == '\n') {
        if (cli->bad_char) {
            cli->len = 0;
            cli->overflow = 0;
            cli->bad_char = 0;
            snprintf(reply_buf, reply_cap, "ERR BAD_CHAR");
            return 1;
        }
        if (cli->overflow) {
            cli->len = 0;
            cli->overflow = 0;
            snprintf(reply_buf, reply_cap, "ERR OVERFLOW");
            return 1;
        }
        if (cli->len == 0) return 0;
        cli->buf[cli->len] = '\0';
        cli->len = 0;
        ExecuteLine(cli, ctrl, cli->buf, now_ms, reply_buf, reply_cap);
        return reply_buf[0] != '\0' ? 1 : 0;
    }

    if (cli->bad_char || cli->overflow) return 0;
    unsigned char u = (unsigned char)ch;
    if (u != '\t' && (u < 0x20u || u > 0x7Eu)) {
        cli->bad_char = 1;
        return 0;
    }
    if (cli->len >= OWL_GIMBAL_CLI_LINE_MAX) {
        cli->overflow = 1;
        return 0;
    }
    cli->buf[cli->len++] = ch;
    return 0;
}

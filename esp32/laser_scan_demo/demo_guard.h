#ifndef OWL_DEMO_GUARD_H
#define OWL_DEMO_GUARD_H

#include <stdint.h>

#include "ground_scan.h"

typedef enum {
    OWL_DEMO_IDLE = 0,
    OWL_DEMO_GRID_SCAN = 1,
    OWL_DEMO_SQUARE = 2,
} OwlDemoMode;

typedef enum {
    OWL_CMD_HELP = 0,
    OWL_CMD_STATUS = 1,
    OWL_CMD_PING = 2,
    OWL_CMD_STOP = 3,
    OWL_CMD_CAL_DEFAULT = 4,
    OWL_CMD_ARM = 5,
    OWL_CMD_FLIP = 6,
    OWL_CMD_GEOM = 7,
    OWL_CMD_CORNERS = 8,
    OWL_CMD_START = 9,
    OWL_CMD_SQUARE = 10,
    OWL_CMD_GOTO = 11,
    OWL_CMD_SQSPEED = 12,
    OWL_CMD_SQCORNERS = 13,
    OWL_CMD_SQHOMOG = 14,
    OWL_CMD_AIM = 15,
} OwlDemoCommandKind;

#ifdef __cplusplus
extern "C" {
#endif

/* Returns 1 if cmd is permitted in the given mode, 0 otherwise. */
int OwlDemoIsCommandAllowed(OwlDemoMode mode, OwlDemoCommandKind cmd);

/* Rejects NUL (0x00), control chars (< 0x20 except tab/CR/LF), and >= 0x7F. */
int OwlDemoLineCharValid(uint8_t ch);

/* Strict unsigned decimal parser checking [min_v, max_v] before narrowing. */
int OwlDemoParseU32Range(const char *s, uint32_t min_v, uint32_t max_v, uint32_t *out);

/*
 * Strictly parses GEOM <H_cm> <y_near_cm> <y_far_cm> <x_half_cm> <tilt_ref_deg> <rows> <cols>
 * using double precision and bounds checks before converting to integer fields.
 */
int OwlDemoParseGeomArgs(const char *h_s, const char *y0_s, const char *y1_s,
                         const char *xh_s, const char *tref_s,
                         const char *rows_s, const char *cols_s,
                         OwlGroundGeom *out_geom);

/* Wrap-safe unsigned timeout check. Returns 1 when expired, 0 otherwise. */
int OwlDemoWatchdogExpired(uint32_t now_ms, uint32_t last_hb_ms, uint32_t timeout_ms);

#ifdef __cplusplus
}
#endif

#endif

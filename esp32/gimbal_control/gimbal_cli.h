#ifndef OWL_GIMBAL_CLI_H
#define OWL_GIMBAL_CLI_H

#include <stddef.h>
#include <stdint.h>

#include "gimbal_controller.h"

#define OWL_GIMBAL_CLI_LINE_MAX 127u
#define OWL_GIMBAL_SERIAL_BUDGET_BYTES 64u

typedef struct {
    char buf[OWL_GIMBAL_CLI_LINE_MAX + 1u];
    size_t len;
    uint8_t overflow;
    uint8_t bad_char;
    uint32_t step_seq;
} OwlGimbalCli;

#ifdef __cplusplus
extern "C" {
#endif

void OwlGimbalCliInit(OwlGimbalCli *cli);
/*
 * Feeds one byte from UART. When a complete line is executed (or rejected),
 * writes a null-terminated reply to reply_buf and returns 1. Otherwise returns 0.
 */
int OwlGimbalCliFeed(OwlGimbalCli *cli, OwlGimbalController *ctrl,
                     char ch, uint32_t now_ms,
                     char *reply_buf, size_t reply_cap);

#ifdef __cplusplus
}
#endif

#endif

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "tft_console_state.h"

int main(void)
{
    OwlTftConsoleState st;
    char buf[16];

    OwlTftConsoleInit(&st);
    assert(st.mode == OWL_TFT_MODE_STANDBY);
    assert(!st.calibrated && !st.scan_active && !st.uart_online);
    assert(strcmp(OwlTftConsoleBanner(&st), "UNCALIBRATED - SCAN LOCKED") == 0);

    /* Uncalibrated start must be rejected */
    assert(!OwlTftConsoleRequestStart(&st));
    assert(st.mode == OWL_TFT_MODE_STANDBY && !st.scan_active);

    /* Valid 0.00 C preserved vs invalid */
    OwlTftConsoleUpdateIr(&st, 1u, 0);
    OwlTftConsoleFormatCentiC(st.ir_centi_c, st.ir_valid, buf, sizeof(buf));
    assert(strcmp(buf, "0.0C") == 0);
    OwlTftConsoleUpdateIr(&st, 0u, 2500);
    OwlTftConsoleFormatCentiC(st.ir_centi_c, st.ir_valid, buf, sizeof(buf));
    assert(strcmp(buf, "--.-C") == 0);

    /* Negative temperature formatting */
    OwlTftConsoleFormatCentiC(-125, 1u, buf, sizeof(buf));
    assert(strcmp(buf, "-1.3C") == 0);

    /* UART2 env update + 32-bit wrap-safe timeout */
    OwlTftConsoleUpdateEnv(&st, UINT32_MAX - 1000u, 2380, 42, 103u);
    assert(st.uart_online && st.env_valid);
    OwlTftConsoleTick(&st, 3999u); /* elapsed = 5000 ms */
    assert(st.uart_online);
    OwlTftConsoleTick(&st, 4000u); /* elapsed = 5001 ms */
    assert(!st.uart_online);

    /* Calibrated start & stop */
    OwlTftConsoleSetCalibration(&st, 1u, 1u);
    assert(strcmp(OwlTftConsoleBanner(&st), "CALIBRATED - HOLD F2 TO SCAN") == 0);
    assert(OwlTftConsoleRequestStart(&st));
    assert(st.mode == OWL_TFT_MODE_HEATMAP && st.scan_active);
    assert(strcmp(OwlTftConsoleBanner(&st), "SCANNING - HOLD F2 TO STOP") == 0);

    /* Stop without any field returns to standby */
    OwlTftConsoleStop(&st);
    assert(!st.scan_active && st.mode == OWL_TFT_MODE_STANDBY);

    /* Field ready switches to heatmap and clamps pct to 100 */
    OwlTftConsoleOnFieldReady(&st, 3120, 2240, 120u, 150u);
    assert(st.mode == OWL_TFT_MODE_HEATMAP && st.has_field);
    assert(st.coverage_pct == 100u && st.scan_progress_pct == 100u);

    /* 5-layer cycle */
    assert(strcmp(OwlTftConsoleLayerName(st.layer), "HEAT") == 0);
    OwlTftConsoleNextLayer(&st); assert(strcmp(OwlTftConsoleLayerName(st.layer), "LINES") == 0);
    OwlTftConsoleNextLayer(&st); assert(strcmp(OwlTftConsoleLayerName(st.layer), "DIFF") == 0);
    OwlTftConsoleNextLayer(&st); assert(strcmp(OwlTftConsoleLayerName(st.layer), "CONF") == 0);
    OwlTftConsoleNextLayer(&st); assert(strcmp(OwlTftConsoleLayerName(st.layer), "RISK") == 0);
    OwlTftConsoleNextLayer(&st); assert(strcmp(OwlTftConsoleLayerName(st.layer), "HEAT") == 0);
    assert(!OwlTftConsoleSetLayer(&st, 5u));

    puts("TFT console state: OK");
    return 0;
}

#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>
#include "tft_console_state.h"
#include "simulated_field.h"
#include "tft_isotherms.h"

int main(void)
{
    OwlTftConsoleState st;
    OwlField field;
    OwlTftFieldStats fs;
    char buf[16];
    uint32_t seq = 0u;

    OwlTftConsoleInit(&st);
    assert(st.mode == OWL_TFT_MODE_STANDBY);
    assert(!st.calibrated && !st.scan_active && !st.uart_online);
    assert(strcmp(OwlTftConsoleBanner(&st), "UNCALIBRATED - SCAN LOCKED") == 0);

    /* Uncalibrated start must be rejected */
    assert(!OwlTftConsoleRequestStart(&st));
    assert(st.mode == OWL_TFT_MODE_STANDBY && !st.scan_active);

    /* Valid 0.00 C preserved vs invalid / INT32_MIN (no UB) */
    OwlTftConsoleUpdateIr(&st, 1u, 0);
    OwlTftConsoleFormatCentiC(st.ir_centi_c, st.ir_valid, buf, sizeof(buf));
    assert(strcmp(buf, "0.0C") == 0);
    OwlTftConsoleUpdateIr(&st, 1u, INT32_MIN);
    assert(!st.ir_valid);
    OwlTftConsoleFormatCentiC(INT32_MIN, 1u, buf, sizeof(buf));
    assert(strcmp(buf, "--.-C") == 0);
    OwlTftConsoleFormatCentiC(-125, 1u, buf, sizeof(buf));
    assert(strcmp(buf, "-1.3C") == 0);

    /* Strict command parsing */
    assert(OwlTftConsoleParseCommand(&st, "CAL garbage", 100u, false, &seq) == OWL_CMD_REJECTED);
    assert(!st.calibrated);
    assert(OwlTftConsoleParseCommand(&st, "CAL 0", 100u, false, &seq) == OWL_CMD_REJECTED);
    assert(OwlTftConsoleParseCommand(&st, "LAYER 256", 100u, false, &seq) == OWL_CMD_REJECTED);
    assert(st.layer == 0u);
    assert(OwlTftConsoleParseCommand(&st, "PING 1 T=nan RH=40 LUX=100", 100u, true, &seq) == OWL_CMD_REJECTED);
    assert(OwlTftConsoleParseCommand(&st, "PING 1 T=999 RH=40 LUX=100", 100u, true, &seq) == OWL_CMD_REJECTED);
    assert(OwlTftConsoleParseCommand(&st, "PING 1 T=24.0 RH=300 LUX=100", 100u, true, &seq) == OWL_CMD_REJECTED);
    assert(!st.uart_online && !st.env_valid);

    /* USB PING must NOT mark UART2 online */
    assert(OwlTftConsoleParseCommand(&st, "PING 1 T=23.8 RH=42 LUX=103", 100u, false, &seq) == OWL_CMD_REDRAW);
    assert(st.env_valid && !st.uart_online);

    /* UART2 PING updates heartbeat + returns PONG action; timeout invalidates env_valid */
    assert(OwlTftConsoleParseCommand(&st, "PING 7 T=23.8 RH=42 LUX=103", UINT32_MAX - 1000u, true, &seq) == OWL_CMD_PONG_REPLY);
    assert(seq == 7u && st.uart_online && st.env_valid);
    OwlTftConsoleTick(&st, 3999u);
    assert(st.uart_online && st.env_valid);
    OwlTftConsoleTick(&st, 4000u);
    assert(!st.uart_online && !st.env_valid);

    /* CAL -> START enters waiting state (no fake field); UNCAL clears scan_active */
    assert(OwlTftConsoleParseCommand(&st, "CAL 2", 5000u, false, &seq) == OWL_CMD_REDRAW);
    assert(st.calibrated && st.cal_id == 2u);
    assert(OwlTftConsoleParseCommand(&st, "START", 5001u, false, &seq) == OWL_CMD_REDRAW);
    assert(st.scan_active && !st.has_field && !st.is_simulated);
    assert(OwlTftConsoleParseCommand(&st, "UNCAL", 5002u, false, &seq) == OWL_CMD_REDRAW);
    assert(!st.calibrated && !st.scan_active && st.mode == OWL_TFT_MODE_STANDBY);
    assert(strcmp(OwlTftConsoleBanner(&st), "UNCALIBRATED - SCAN LOCKED") == 0);

    /* Real stats from simulated phase 0 field (not hardcoded 30.50/22.10/100%) */
    OwlGenerateField(&field, 0u);
    assert(OwlTftConsoleComputeFieldStats(&field, &fs));
    assert(fs.is_simulated == 1u);
    assert(fs.valid_points == 360u);
    assert(fs.covered_cells == 317u);
    assert(fs.min_centi_c == 2130);
    assert(fs.max_centi_c == 3148);
    assert(fs.coverage_pct == 52u);
    assert(fs.sample_progress_pct == 59u);
    OwlTftConsoleApplyFieldStats(&st, &fs);
    assert(st.has_field && st.is_simulated && !st.scan_active);
    assert(strcmp(OwlTftConsoleLayerLegend(&st), "20-32C") == 0);
    assert(OwlTftConsoleSetLayer(&st, 2u)); /* DIFF without cells -> NO DATA */
    assert(strcmp(OwlTftConsoleLayerLegend(&st), "NO DATA") == 0);

    /* 384-wide stride extraction test across all 5 layers at rows 120..127 */
    {
        static uint8_t full_tile[480u * 8u * 2u];
        static uint8_t map_tile[384u * 8u * 2u];
        for (unsigned layer = 0u; layer < 5u; ++layer) {
            assert(OwlRenderLayerRows(&field, (OwlTftLayer)layer, 120u, 8u,
                                      full_tile, sizeof(full_tile)) == 0);
            assert(OwlTftExtractMapTile(full_tile, 8u, map_tile, sizeof(map_tile)));
            for (unsigned r = 0u; r < 8u; ++r) {
                assert(memcmp(map_tile + r * 384u * 2u,
                              full_tile + r * 480u * 2u,
                              384u * 2u) == 0);
            }
        }
    }

    /* Re-review 1: DEMO -> CAL 17 -> START must clear stale simulated field & stats */
    assert(OwlTftConsoleParseCommand(&st, "CAL 17", 6000u, false, &seq) == OWL_CMD_REDRAW);
    assert(OwlTftConsoleParseCommand(&st, "START", 6001u, false, &seq) == OWL_CMD_REDRAW);
    assert(st.scan_active && !st.has_field && !st.is_simulated && !st.has_cells);
    assert(st.coverage_pct == 0u && st.sample_progress_pct == 0u &&
           st.min_centi_c == 0 && st.max_centi_c == 0);

    /* Re-review 2: cross-ms jitter & USB env expiry */
    OwlTftConsoleInit(&st);
    assert(OwlTftConsoleParseCommand(&st, "PING 1 T=23.8 RH=42 LUX=103", 101u, true, &seq) == OWL_CMD_PONG_REPLY);
    OwlTftConsoleTick(&st, 100u); /* 1ms earlier timestamp must NOT false-expire */
    assert(st.uart_online && st.env_valid);
    OwlTftConsoleInit(&st);
    assert(OwlTftConsoleParseCommand(&st, "PING 2 T=23.8 RH=42 LUX=103", 1000u, false, &seq) == OWL_CMD_REDRAW);
    assert(!st.uart_online && st.env_valid);
    assert(strcmp(OwlTftConsoleEnvLabel(&st), "AIR(TEST)") == 0);
    OwlTftConsoleTick(&st, 6001u); /* USB env expires after 5000 ms */
    assert(!st.env_valid);
    assert(strcmp(OwlTftConsoleEnvLabel(&st), "AIR") == 0);
    assert(OwlTftConsoleParseCommand(&st, "PING 3 T=23.8 RH=42 LUX=103", 6100u, true, &seq) == OWL_CMD_PONG_REPLY);
    assert(strcmp(OwlTftConsoleEnvLabel(&st), "AIR") == 0);

    /* Re-review 3: strict line framer (embedded NUL/CR) & PING separator/precision */
    {
        OwlTftLineFramer f;
        OwlTftLineFramerInit(&f);
        const char bad_nul[] = "CAL 17\0garbage\n";
        bool got = false;
        for (size_t i = 0; i < sizeof(bad_nul) - 1u; ++i) {
            got |= OwlTftLineFramerFeed(&f, (uint8_t)bad_nul[i]);
        }
        assert(!got);
        const char bad_cr[] = "CA\rL 17\n";
        got = false;
        for (size_t i = 0; i < sizeof(bad_cr) - 1u; ++i) {
            got |= OwlTftLineFramerFeed(&f, (uint8_t)bad_cr[i]);
        }
        assert(!got);
        const char ok_crlf[] = "CAL 17\r\n";
        got = false;
        for (size_t i = 0; i < sizeof(ok_crlf) - 1u; ++i) {
            got |= OwlTftLineFramerFeed(&f, (uint8_t)ok_crlf[i]);
        }
        assert(got && strcmp(f.buf, "CAL 17") == 0);
        assert(OwlTftConsoleParseCommand(&st, "PING 1T=23.8RH=42LUX=103", 100u, true, &seq) == OWL_CMD_REJECTED);
        assert(OwlTftConsoleParseCommand(&st, "PING 1 T=125.009 RH=42 LUX=103", 100u, true, &seq) == OWL_CMD_REJECTED);
    }

    puts("TFT console state: OK");
    return 0;
}

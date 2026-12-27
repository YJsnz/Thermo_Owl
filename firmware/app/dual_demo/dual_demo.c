#include <stdio.h>
#include "cmsis_os2.h"
#include "ohos_init.h"
#include "simulated_field.h"
#include "st7796s.h"
#include "tft_isotherms.h"
#include "tft_spi.h"

static OwlSimulatedField field;
static OwlSt7796s display;
static uint8_t tile[OWL_TFT_TILE_BYTES];

static int Delay(void *ctx, unsigned int ms)
{
    (void)ctx;
    uint32_t hz = osKernelGetTickFreq();
    if (!hz) return -1;
    uint32_t ticks = (ms * hz + 999u) / 1000u;
    return osDelay(ticks ? ticks : 1u) == osOK ? 0 : -1;
}

static void TftTask(void *argument)
{
    (void)argument;
    uint32_t phase = 0;
    for (;;) {
        if (!display.ready) {
            if (OwlTftBusInit() ||
                OwlSt7796sInit(&display, OwlTftBusWrite, OwlTftBusReset, Delay, NULL)) {
                printf("[Thermo_Owl] TFT init failed, retrying\n");
                if (Delay(NULL, 2000)) return;
                continue;
            }
            printf("[Thermo_Owl] TFT ST7796S simulation started\n");
        }
        OwlGenerateField(&field, phase);
        for (unsigned int y = 0; y < OWL_TFT_HEIGHT; y += OWL_TFT_TILE_ROWS) {
            if (OwlRenderIsothermRows(&field, y, OWL_TFT_TILE_ROWS, tile, sizeof(tile)) ||
                OwlSt7796sRows(&display, y, OWL_TFT_TILE_ROWS, tile, sizeof(tile))) {
                display.ready = 0;
                printf("[Thermo_Owl] TFT frame failed, retrying\n");
                break;
            }
            /* Let OLED and system tasks run between transfers. */
            if (osDelay(1) != osOK) return;
        }
        if (display.ready) ++phase;
        if (Delay(NULL, display.ready ? 1000u : 2000u)) return;
    }
}

static void DualTftDemo(void)
{
    const osThreadAttr_t attr = {
        .name = "owl_tft",
        .stack_size = 4096,
        .priority = osPriorityBelowNormal,
    };
    if (osThreadNew(TftTask, NULL, &attr) == NULL)
        printf("[Thermo_Owl] TFT task creation failed\n");
}

/* OLED registers its own feature and continues independently. */
APP_FEATURE_INIT(DualTftDemo);

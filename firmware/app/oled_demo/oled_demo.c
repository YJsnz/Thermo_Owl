#include <stdio.h>
#include "cmsis_os2.h"
#include "ohos_init.h"
#include "oled_i2c.h"
#include "ssd1309.h"
#include "temperature_history.h"
#include "oled_curve.h"

static OwlTemperatureHistory history;
static OwlSsd1309 display;
static uint8_t frame[OWL_OLED_BYTES];

static int DelayMs(uint32_t ms, uint32_t hz)
{
    uint32_t ticks = (ms * hz + 999u) / 1000u;
    return osDelay(ticks ? ticks : 1u) == osOK ? 0 : -1;
}

static int StartDisplay(uint32_t hz)
{
#if OWL_OLED_EXTERNAL_RESET
    if (OwlOledResetLevel(0) != 0 || DelayMs(10, hz) != 0 ||
        OwlOledResetLevel(1) != 0 || DelayMs(20, hz) != 0) return -1;
#else
    if (DelayMs(50, hz) != 0) return -1;
#endif
    return OwlSsd1309Init(&display, OwlOledBusWrite, NULL);
}

static void OledDemoTask(void *argument)
{
    (void)argument;
    uint32_t hz = osKernelGetTickFreq();
    uint32_t seconds = OWL_WINDOW_SECONDS;
    int ready = 0;
    if (!hz || OwlOledBusInit() != 0) {
        printf("[Thermo_Owl] OLED bus init failed\n");
        return;
    }
    OwlSeedSimulation(&history);
    printf("[Thermo_Owl] OLED simulation v1, I2C1 addr=0x%02X\n", OWL_OLED_ADDRESS);
    for (;;) {
        if (!ready) {
            ready = StartDisplay(hz) == 0;
            if (!ready) printf("[Thermo_Owl] OLED init failed, retrying\n");
        }
        if (ready) {
            OwlRenderSimulatedCurve(frame, &history, seconds);
            if (OwlSsd1309Refresh(&display, frame) != 0) {
                ready = 0;
                printf("[Thermo_Owl] OLED refresh failed, retrying\n");
            }
        }
        if (DelayMs(OWL_SAMPLE_SECONDS * 1000u, hz) != 0) return;
        seconds += OWL_SAMPLE_SECONDS;
        OwlHistoryPush(&history, OwlSimulatedTemperature(seconds));
    }
}

static void OledDemo(void)
{
    const osThreadAttr_t attr = {
        .name = "owl_oled",
        .stack_size = 4096,
        .priority = osPriorityNormal,
    };
    if (osThreadNew(OledDemoTask, NULL, &attr) == NULL)
        printf("[Thermo_Owl] OLED task creation failed\n");
}

APP_FEATURE_INIT(OledDemo);

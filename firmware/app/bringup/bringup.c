#include <stdio.h>
#include "cmsis_os2.h"
#include "ohos_init.h"
#include "buttons.h"
#include "button_debounce.h"

static void ButtonMonitor(void *argument)
{
    (void)argument;
    const uint32_t hz = osKernelGetTickFreq();
    if (hz == 0 || OwlButtonsInit() != 0) {
        printf("[Thermo_Owl] button init failed\n");
        return;
    }
    const uint32_t interval = (hz + 99u) / 100u;
    OwlButtonDebounce f1 = {0}, f2 = {0};
    for (;;) {
        unsigned int mask;
        if (OwlButtonsRead(&mask) != 0) {
            printf("[Thermo_Owl] button read failed\n");
            return;
        }
        if (OwlButtonUpdate(&f1, (mask & OWL_BUTTON_F1) != 0)) {
            printf("[Thermo_Owl] F1 %s\n", f1.stable ? "pressed" : "released");
        }
        if (OwlButtonUpdate(&f2, (mask & OWL_BUTTON_F2) != 0)) {
            printf("[Thermo_Owl] F2 %s\n", f2.stable ? "pressed" : "released");
        }
        if (osDelay(interval) != osOK) {
            printf("[Thermo_Owl] button delay failed\n");
            return;
        }
    }
}

static void Heartbeat(void *argument)
{
    (void)argument;
    const uint32_t hz = osKernelGetTickFreq();
    unsigned int sequence = 0;
    if (hz == 0) {
        printf("[Thermo_Owl] invalid tick rate\n");
        return;
    }
    for (;;) {
        printf("[Thermo_Owl] heartbeat=%u\n", sequence++);
        if (osDelay(hz) != osOK) {
            printf("[Thermo_Owl] delay failed\n");
            return;
        }
    }
}

static void Bringup(void)
{
    const osThreadAttr_t attr = {
        .name = "owl_boot",
        .stack_size = 4096,
        .priority = osPriorityNormal,
    };
    printf("[Thermo_Owl] boot bringup-v1 BearPi-HM Nano\n");
    if (osThreadNew(Heartbeat, NULL, &attr) == NULL) {
        printf("[Thermo_Owl] thread creation failed\n");
    }
    const osThreadAttr_t buttons = {
        .name = "owl_buttons",
        .stack_size = 2048,
        .priority = osPriorityNormal,
    };
    if (osThreadNew(ButtonMonitor, NULL, &buttons) == NULL) {
        printf("[Thermo_Owl] button thread creation failed\n");
    }
}

APP_FEATURE_INIT(Bringup);

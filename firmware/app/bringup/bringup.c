#include <stdio.h>
#include "cmsis_os2.h"
#include "ohos_init.h"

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
}

APP_FEATURE_INIT(Bringup);

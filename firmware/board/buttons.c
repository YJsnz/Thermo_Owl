#include "buttons.h"
#include "wifiiot_gpio.h"
#include "wifiiot_gpio_ex.h"

int OwlButtonsInit(void)
{
    return GpioInit() == 0 ? OwlButtonsConfigure() : -1;
}

int OwlButtonsConfigure(void)
{
    if (IoSetFunc(WIFI_IOT_IO_NAME_GPIO_11, WIFI_IOT_IO_FUNC_GPIO_11_GPIO) != 0 ||
        IoSetFunc(WIFI_IOT_IO_NAME_GPIO_12, WIFI_IOT_IO_FUNC_GPIO_12_GPIO) != 0 ||
        GpioSetDir(WIFI_IOT_GPIO_IDX_11, WIFI_IOT_GPIO_DIR_IN) != 0 ||
        GpioSetDir(WIFI_IOT_GPIO_IDX_12, WIFI_IOT_GPIO_DIR_IN) != 0 ||
        IoSetPull(WIFI_IOT_IO_NAME_GPIO_11, WIFI_IOT_IO_PULL_UP) != 0 ||
        IoSetPull(WIFI_IOT_IO_NAME_GPIO_12, WIFI_IOT_IO_PULL_UP) != 0) {
        return -1;
    }
    return 0;
}

int OwlButtonsRead(unsigned int *pressed_mask)
{
    WifiIotGpioValue f1, f2;
    if (pressed_mask == 0 ||
        GpioGetInputVal(WIFI_IOT_GPIO_IDX_11, &f1) != 0 ||
        GpioGetInputVal(WIFI_IOT_GPIO_IDX_12, &f2) != 0) {
        return -1;
    }
    *pressed_mask = (f1 == 0 ? OWL_BUTTON_F1 : 0u) |
                    (f2 == 0 ? OWL_BUTTON_F2 : 0u);
    return 0;
}

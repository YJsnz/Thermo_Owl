#ifndef OWL_GPIO_READY_H
#define OWL_GPIO_READY_H

#include "wifiiot_gpio.h"
#include "wifiiot_errno.h"

/* SDK startup or another display task may have initialized GPIO already. */
static inline int OwlEnsureGpio(void)
{
    unsigned int result = GpioInit();
    return result == 0 || result == WIFI_IOT_ERR_GPIO_REPEAT_INIT ? 0 : -1;
}

#endif

#include "oled_i2c.h"
#include "gpio_ready.h"
#include "wifiiot_gpio.h"
#include "wifiiot_gpio_ex.h"
#include "wifiiot_i2c.h"

int OwlOledBusInit(void)
{
    if (OwlEnsureGpio() != 0 ||
        IoSetFunc(WIFI_IOT_IO_NAME_GPIO_0, WIFI_IOT_IO_FUNC_GPIO_0_I2C1_SDA) != 0 ||
        IoSetFunc(WIFI_IOT_IO_NAME_GPIO_1, WIFI_IOT_IO_FUNC_GPIO_1_I2C1_SCL) != 0) return -1;
#if OWL_OLED_EXTERNAL_RESET
    if (IoSetFunc(WIFI_IOT_IO_NAME_GPIO_2, WIFI_IOT_IO_FUNC_GPIO_2_GPIO) != 0 ||
        GpioSetDir(WIFI_IOT_GPIO_IDX_2, WIFI_IOT_GPIO_DIR_OUT) != 0) return -1;
#endif
    if (I2cInit(WIFI_IOT_I2C_IDX_1, 100000) != 0) return -1;
    return 0;
}

int OwlOledResetLevel(int released)
{
#if OWL_OLED_EXTERNAL_RESET
    return GpioSetOutputVal(WIFI_IOT_GPIO_IDX_2,
        released ? WIFI_IOT_GPIO_VALUE1 : WIFI_IOT_GPIO_VALUE0) == 0 ? 0 : -1;
#else
    (void)released;
    return -1;
#endif
}

int OwlOledBusWrite(void *context, const uint8_t *bytes, size_t length)
{
    (void)context;
    if (!bytes || length == 0 || length > 33) return -1;
    WifiIotI2cData data = {0};
    /* SDK accepts the 8-bit address including the R/W bit. */
    data.sendBuf = (unsigned char *)bytes;
    data.sendLen = (unsigned int)length;
    return I2cWrite(WIFI_IOT_I2C_IDX_1, OWL_OLED_ADDRESS << 1, &data) == 0 ? 0 : -1;
}

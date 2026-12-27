#include "tft_spi.h"
#include "gpio_ready.h"
#include "wifiiot_gpio.h"
#include "wifiiot_gpio_ex.h"
#include "wifiiot_spi.h"

/* Separate from OLED IO00/01. CS, DC and reset use software GPIO. */
static int Output(WifiIotIoName name, unsigned char func, WifiIotGpioIdx pin,
                  WifiIotGpioValue value)
{
    if (IoSetFunc(name, func) != 0 || GpioSetDir(pin, WIFI_IOT_GPIO_DIR_OUT) != 0 ||
        GpioSetOutputVal(pin, value) != 0) return -1;
    return 0;
}

int OwlTftBusInit(void)
{
    static int initialized;
    if (initialized) return 0;
    if (OwlEnsureGpio() != 0 ||
        Output(WIFI_IOT_IO_NAME_GPIO_5, WIFI_IOT_IO_FUNC_GPIO_5_GPIO, WIFI_IOT_GPIO_IDX_5, WIFI_IOT_GPIO_VALUE1) ||
        Output(WIFI_IOT_IO_NAME_GPIO_7, WIFI_IOT_IO_FUNC_GPIO_7_GPIO, WIFI_IOT_GPIO_IDX_7, WIFI_IOT_GPIO_VALUE0) ||
        Output(WIFI_IOT_IO_NAME_GPIO_8, WIFI_IOT_IO_FUNC_GPIO_8_GPIO, WIFI_IOT_GPIO_IDX_8, WIFI_IOT_GPIO_VALUE1) ||
        IoSetFunc(WIFI_IOT_IO_NAME_GPIO_9, WIFI_IOT_IO_FUNC_GPIO_9_SPI0_TXD) != 0 ||
        IoSetFunc(WIFI_IOT_IO_NAME_GPIO_10, WIFI_IOT_IO_FUNC_GPIO_10_SPI0_CK) != 0) return -1;
    WifiIotSpiCfgInitParam init = {0};
    WifiIotSpiCfgBasicInfo config = {0};
    config.cpol = WIFI_IOT_SPI_CFG_CLOCK_CPOL_0;
    config.cpha = WIFI_IOT_SPI_CFG_CLOCK_CPHA_0;
    config.framMode = WIFI_IOT_SPI_CFG_FRAM_MODE_MOTOROLA;
    config.dataWidth = WIFI_IOT_SPI_CFG_DATA_WIDTH_E_8BIT;
    config.endian = WIFI_IOT_SPI_CFG_ENDIAN_BIG;
    config.freq = 4000000;
    unsigned int result = SpiInit(WIFI_IOT_SPI_ID_0, init, &config);
    if (result == WIFI_IOT_ERR_SPI_REINIT)
        result = SpiSetBasicInfo(WIFI_IOT_SPI_ID_0, &config);
    if (result != 0) return -1;
    initialized = 1;
    return 0;
}

int OwlTftBusWrite(void *ctx, int data, const uint8_t *bytes, size_t length)
{
    (void)ctx;
    if (!bytes || !length) return -1;
    if (GpioSetOutputVal(WIFI_IOT_GPIO_IDX_7, data ? WIFI_IOT_GPIO_VALUE1 : WIFI_IOT_GPIO_VALUE0) != 0 ||
        GpioSetOutputVal(WIFI_IOT_GPIO_IDX_5, WIFI_IOT_GPIO_VALUE0) != 0) return -1;
    int result = 0;
    while (length) {
        unsigned int n = length > 1024 ? 1024 : (unsigned int)length;
        if (SpiHostWrite(WIFI_IOT_SPI_ID_0, (char *)bytes, n) != 0) {
            result = -1;
            break;
        }
        bytes += n;
        length -= n;
    }
    if (GpioSetOutputVal(WIFI_IOT_GPIO_IDX_5, WIFI_IOT_GPIO_VALUE1) != 0) result = -1;
    return result;
}

int OwlTftBusReset(void *ctx, int released)
{
    (void)ctx;
    return GpioSetOutputVal(WIFI_IOT_GPIO_IDX_8,
        released ? WIFI_IOT_GPIO_VALUE1 : WIFI_IOT_GPIO_VALUE0) == 0 ? 0 : -1;
}

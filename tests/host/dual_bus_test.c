#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "wifiiot_gpio.h"
#include "wifiiot_gpio_ex.h"
#include "wifiiot_errno.h"
#include "wifiiot_i2c.h"
#include "wifiiot_spi.h"
#include "gpio_ready.h"
#include "oled_i2c.h"
#include "tft_spi.h"

static int gpio_ready = 1, spi_configured, fail_config, writes;
static int levels[15];
static unsigned int gpio_error;

unsigned int GpioInit(void)
{
    if (gpio_error) return gpio_error;
    if (gpio_ready) return WIFI_IOT_ERR_GPIO_REPEAT_INIT;
    gpio_ready = 1;
    return 0;
}
unsigned int IoSetFunc(WifiIotIoName id, unsigned char val)
{
    (void)id; (void)val;
    return 0;
}
unsigned int GpioSetDir(WifiIotGpioIdx id, WifiIotGpioDir dir)
{
    (void)id; (void)dir;
    return 0;
}
unsigned int GpioSetOutputVal(WifiIotGpioIdx id, WifiIotGpioValue val)
{
    levels[id] = val;
    return 0;
}
unsigned int I2cInit(WifiIotI2cIdx id, unsigned int baudrate)
{
    assert(id == WIFI_IOT_I2C_IDX_1 && baudrate == 100000);
    return 0;
}
unsigned int I2cWrite(WifiIotI2cIdx id, unsigned short addr, const WifiIotI2cData *data)
{
    (void)id; (void)addr; (void)data;
    return 0;
}
unsigned int SpiInit(WifiIotSpiIdx id, WifiIotSpiCfgInitParam init, const WifiIotSpiCfgBasicInfo *cfg)
{
    (void)init; (void)cfg;
    assert(id == WIFI_IOT_SPI_ID_0);
    return WIFI_IOT_ERR_SPI_REINIT;
}
unsigned int SpiSetBasicInfo(WifiIotSpiIdx id, const WifiIotSpiCfgBasicInfo *cfg)
{
    assert(id == WIFI_IOT_SPI_ID_0 && cfg->cpol == 0 && cfg->cpha == 0);
    assert(cfg->dataWidth == WIFI_IOT_SPI_CFG_DATA_WIDTH_E_8BIT && cfg->freq == 4000000);
    if (fail_config) { fail_config = 0; return 1; }
    spi_configured = 1;
    return 0;
}
unsigned int SpiHostWrite(WifiIotSpiIdx id, char *data, unsigned int length)
{
    assert(id == WIFI_IOT_SPI_ID_0 && data && length && length <= 1024);
    assert(levels[5] == 0);
    ++writes;
    return 0;
}

int main(int argc, char **argv)
{
    assert(argc == 2);
    gpio_error = 1;
    assert(OwlEnsureGpio() != 0);
    gpio_error = 0;
    fail_config = 1;
    if (atoi(argv[1]) == 0) assert(OwlOledBusInit() == 0);
    assert(OwlTftBusInit() != 0);
    assert(OwlTftBusInit() == 0 && spi_configured);
    if (atoi(argv[1]) != 0) assert(OwlOledBusInit() == 0);
    static uint8_t data[2050];
    assert(OwlTftBusWrite(NULL, 1, data, sizeof(data)) == 0);
    assert(writes == 3 && levels[5] == 1 && levels[7] == 1);
    puts("Dual bus startup: OK");
    return 0;
}

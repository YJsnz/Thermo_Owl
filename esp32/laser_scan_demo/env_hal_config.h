#ifndef OWL_ENV_HAL_CONFIG_H
#define OWL_ENV_HAL_CONFIG_H

/* Conflict-free ESP32 GPIO assignments alongside TFT SPI and dual SG90 servos (13, 14). */
#define OWL_DHT11_PIN 25
#define OWL_BH1750_SDA_PIN 21
#define OWL_BH1750_SCL_PIN 22

/* Default: use dedicated hardware 3V3 / GND rails (-1).
 * Define OWL_ENV_BENCH_GPIO_POWER explicitly for temporary low-current bench GPIO power. */
#ifdef OWL_ENV_BENCH_GPIO_POWER
#define OWL_DHT11_VCC_PIN 26
#define OWL_DHT11_GND_PIN 27
#define OWL_BH1750_VCC_PIN 32
#define OWL_BH1750_GND_PIN 33
#else
#define OWL_DHT11_VCC_PIN -1
#define OWL_DHT11_GND_PIN -1
#define OWL_BH1750_VCC_PIN -1
#define OWL_BH1750_GND_PIN -1
#endif

#define OWL_DHT11_SAMPLE_PERIOD_MS 3000u
#define OWL_BH1750_SAMPLE_PERIOD_MS 1000u

#endif /* OWL_ENV_HAL_CONFIG_H */

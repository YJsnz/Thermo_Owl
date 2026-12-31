#ifndef OWL_BH1750_HAL_CONFIG_H
#define OWL_BH1750_HAL_CONFIG_H

/* Default hardware I2C pins on ESP32 (completely free, no conflict with TFT or DHT11). */
#define OWL_BH1750_SDA_PIN 21
#define OWL_BH1750_SCL_PIN 22

/* Default: use dedicated hardware 3V3 / GND rails (-1).
 * Define OWL_BH1750_BENCH_GPIO_POWER explicitly to use GPIO32/33 for temporary ~0.12 mA bench tests. */
#ifdef OWL_BH1750_BENCH_GPIO_POWER
#define OWL_BH1750_VCC_PIN 32
#define OWL_BH1750_GND_PIN 33
#else
#define OWL_BH1750_VCC_PIN -1
#define OWL_BH1750_GND_PIN -1
#endif

#define OWL_BH1750_SAMPLE_PERIOD_MS 1000u

#endif /* OWL_BH1750_HAL_CONFIG_H */

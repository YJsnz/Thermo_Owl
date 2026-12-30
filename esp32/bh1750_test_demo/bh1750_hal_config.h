#ifndef OWL_BH1750_HAL_CONFIG_H
#define OWL_BH1750_HAL_CONFIG_H

/* Default hardware I2C pins on ESP32 (completely free, no conflict with TFT or DHT11). */
#define OWL_BH1750_SDA_PIN 21
#define OWL_BH1750_SCL_PIN 22

/* Optional GPIO power rail for micro-current (~0.12 mA) BH1750 bench test when 3V3/GND headers are full.
 * Set to -1 when wired directly to hardware 3V3 / GND rails. */
#define OWL_BH1750_VCC_PIN 32
#define OWL_BH1750_GND_PIN 33

#define OWL_BH1750_SAMPLE_PERIOD_MS 1000u

#endif /* OWL_BH1750_HAL_CONFIG_H */

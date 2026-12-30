#ifndef OWL_DHT11_HAL_CONFIG_H
#define OWL_DHT11_HAL_CONFIG_H

/* Safe free GPIO on ESP32 (no strapping conflict, supports internal pull-up). */
#define OWL_DHT11_PIN 25
/* Default: use dedicated hardware 3V3 / GND rails (-1).
 * Define OWL_DHT11_BENCH_GPIO_POWER explicitly to use GPIO26/27 for temporary <5mA bench tests. */
#ifdef OWL_DHT11_BENCH_GPIO_POWER
#define OWL_DHT11_VCC_PIN 26
#define OWL_DHT11_GND_PIN 27
#else
#define OWL_DHT11_VCC_PIN -1
#define OWL_DHT11_GND_PIN -1
#endif
#define OWL_DHT11_SAMPLE_PERIOD_MS 3000u

#endif /* OWL_DHT11_HAL_CONFIG_H */

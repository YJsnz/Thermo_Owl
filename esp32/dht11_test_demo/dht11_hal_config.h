#ifndef OWL_DHT11_HAL_CONFIG_H
#define OWL_DHT11_HAL_CONFIG_H

/* Safe free GPIO on ESP32 (no strapping conflict, supports internal pull-up). */
#define OWL_DHT11_PIN 25
/* Optional GPIO power rail for micro-current (<5mA) DHT11 bench test when 3V3/GND headers are full.
 * Set to -1 when wired directly to hardware 3V3 / GND rails. */
#define OWL_DHT11_VCC_PIN 26
#define OWL_DHT11_GND_PIN 27
#define OWL_DHT11_SAMPLE_PERIOD_MS 3000u

#endif /* OWL_DHT11_HAL_CONFIG_H */

#ifndef OWL_DHT11_HAL_CONFIG_H
#define OWL_DHT11_HAL_CONFIG_H

/* Safe free GPIO on ESP32 (no strapping conflict, supports internal pull-up). */
#define OWL_DHT11_PIN 25
#define OWL_DHT11_SAMPLE_PERIOD_MS 3000u

#endif /* OWL_DHT11_HAL_CONFIG_H */

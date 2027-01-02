#ifndef THERMO_OWL_HI3861_WIFI_MQTT_H
#define THERMO_OWL_HI3861_WIFI_MQTT_H

#include <stddef.h>
#include <stdint.h>

#include "net_provision_cfg.h"

#ifdef __cplusplus
extern "C" {
#endif

/* No hardcoded default public SoftAP PSK. Supply THERMO_OWL_AP_PSK via build flags
 * or derive a per-device passphrase at runtime. */

int owl_hi3861_net_load_config(owl_net_config_t *cfg);
int owl_hi3861_net_save_config(const owl_net_config_t *cfg);
int owl_hi3861_net_start_softap_portal(const owl_net_config_t *cur, owl_net_config_t *out);
int owl_hi3861_net_connect_sta(const owl_net_config_t *cfg);
int owl_hi3861_mqtt_connect(const owl_net_config_t *cfg);
int owl_hi3861_mqtt_publish(const char *topic, const char *payload, size_t payload_len, uint8_t qos);
void owl_hi3861_mqtt_ping(void);
void owl_hi3861_mqtt_close(void);
void owl_hi3861_net_start_thread(void);
int owl_hi3861_net_stop_thread(void);

#ifdef __cplusplus
}
#endif

#endif /* THERMO_OWL_HI3861_WIFI_MQTT_H */

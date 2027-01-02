#ifndef THERMO_OWL_NET_PROVISION_CFG_H
#define THERMO_OWL_NET_PROVISION_CFG_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OWL_NET_DEFAULT_AP_SSID   "ThermoOwl_Setup"
#define OWL_NET_DEFAULT_PORTAL_IP "192.168.4.1"
#define OWL_NET_DEFAULT_MQTT_PORT 1883u
#define OWL_NET_DEFAULT_DEVICE_ID "bearpi-01"

typedef struct {
    char ssid[33];
    char password[65];
    char broker_host[65];
    uint16_t broker_port;
    char device_id[33];
    char mqtt_user[33];
    char mqtt_pass[65];
    uint8_t valid;
} owl_net_config_t;

void owl_net_config_init(owl_net_config_t *cfg);

/* URL-decode src into dst (replaces '+' with ' ', decodes %XX, strips CR/LF).
 * Returns decoded length (>=0) or -1 on error/truncation. */
int owl_net_url_decode(const char *src, size_t src_len, char *dst, size_t dst_cap);

/* Parse application/x-www-form-urlencoded POST body into out.
 * Required fields: ssid, broker. Optional: pass, port, device, user, mpass.
 * Returns 0 on valid configuration, <0 on invalid input. */
int owl_net_parse_form_body(const char *body, size_t body_len, owl_net_config_t *out);

/* Render compact mobile-friendly HTML provisioning portal for http://192.168.4.1/.
 * Returns bytes written (excluding NUL) or -1 on insufficient buffer. */
int owl_net_render_portal_html(char *buf, size_t cap, const owl_net_config_t *cur);

#ifdef __cplusplus
}
#endif

#endif /* THERMO_OWL_NET_PROVISION_CFG_H */

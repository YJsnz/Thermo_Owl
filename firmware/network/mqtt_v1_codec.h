#ifndef THERMO_OWL_MQTT_V1_CODEC_H
#define THERMO_OWL_MQTT_V1_CODEC_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Encode MQTT 3.1.1 CONNECT packet. Returns byte length or -1 on error. */
int owl_mqtt_encode_connect(
    uint8_t *buf,
    size_t cap,
    const char *client_id,
    const char *username,
    const char *password,
    uint16_t keepalive_s);

/* Encode MQTT 3.1.1 PUBLISH packet (QoS 0 or 1, retain=0). Returns byte length or -1. */
int owl_mqtt_encode_publish(
    uint8_t *buf,
    size_t cap,
    const char *topic,
    const char *payload,
    size_t payload_len,
    uint8_t qos,
    uint16_t packet_id);

/* Encode MQTT 3.1.1 PINGREQ packet (2 bytes). Returns 2 or -1. */
int owl_mqtt_encode_pingreq(uint8_t *buf, size_t cap);

/* Format contracts/v1 env message JSON. Returns byte length or -1. */
int owl_mqtt_format_env_json(
    char *buf,
    size_t cap,
    const char *device,
    const char *boot_id,
    uint32_t seq,
    uint32_t t_mono_ms,
    const char *kind,
    int32_t value,
    const char *unit,
    uint32_t flags);

/* Format contracts/v1 os task_trace message JSON. Returns byte length or -1. */
int owl_mqtt_format_os_json(
    char *buf,
    size_t cap,
    const char *device,
    const char *boot_id,
    uint32_t seq,
    uint32_t t_mono_ms,
    const char *task,
    uint32_t instance,
    uint32_t release_ms,
    uint32_t start_ms,
    uint32_t finish_ms,
    uint32_t due_ms,
    uint32_t wait_ms,
    uint32_t budget_ms,
    const char *reason);

#ifdef __cplusplus
}
#endif

#endif /* THERMO_OWL_MQTT_V1_CODEC_H */

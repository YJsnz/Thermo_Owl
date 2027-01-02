#include "mqtt_v1_codec.h"

#include <stdio.h>
#include <string.h>

static int encode_rem_len(uint8_t *buf, size_t cap, size_t len) {
    size_t pos = 0;
    do {
        if (pos >= cap) return -1;
        uint8_t byte = (uint8_t)(len % 128u);
        len /= 128u;
        if (len > 0) byte |= 0x80u;
        buf[pos++] = byte;
    } while (len > 0);
    return (int)pos;
}

static int write_mqtt_str(uint8_t *buf, size_t cap, size_t *pos, const char *s) {
    size_t n = s ? strlen(s) : 0;
    if (n > 0xFFFFu || *pos + 2 + n > cap) return -1;
    buf[(*pos)++] = (uint8_t)((n >> 8) & 0xFFu);
    buf[(*pos)++] = (uint8_t)(n & 0xFFu);
    if (n > 0) {
        memcpy(buf + *pos, s, n);
        *pos += n;
    }
    return 0;
}

int owl_mqtt_encode_connect(
    uint8_t *buf,
    size_t cap,
    const char *client_id,
    const char *username,
    const char *password,
    uint16_t keepalive_s) {
    if (!buf || !client_id || client_id[0] == '\0') return -1;

    uint8_t flags = 0x02u; /* Clean Session */
    size_t has_user = (username && username[0] != '\0');
    size_t has_pass = (password && password[0] != '\0');
    if (has_user) flags |= 0x80u;
    if (has_pass) flags |= 0x40u;

    size_t rem = 10u + 2u + strlen(client_id);
    if (has_user) rem += 2u + strlen(username);
    if (has_pass) rem += 2u + strlen(password);

    uint8_t rem_buf[4];
    int rem_bytes = encode_rem_len(rem_buf, sizeof(rem_buf), rem);
    if (rem_bytes < 0 || 1u + (size_t)rem_bytes + rem > cap) return -1;

    size_t pos = 0;
    buf[pos++] = 0x10u; /* CONNECT */
    memcpy(buf + pos, rem_buf, (size_t)rem_bytes);
    pos += (size_t)rem_bytes;

    /* Protocol Name "MQTT" + Level 4 (3.1.1) */
    if (write_mqtt_str(buf, cap, &pos, "MQTT") < 0) return -1;
    buf[pos++] = 0x04u;
    buf[pos++] = flags;
    buf[pos++] = (uint8_t)((keepalive_s >> 8) & 0xFFu);
    buf[pos++] = (uint8_t)(keepalive_s & 0xFFu);

    if (write_mqtt_str(buf, cap, &pos, client_id) < 0) return -1;
    if (has_user && write_mqtt_str(buf, cap, &pos, username) < 0) return -1;
    if (has_pass && write_mqtt_str(buf, cap, &pos, password) < 0) return -1;
    return (int)pos;
}

int owl_mqtt_encode_publish(
    uint8_t *buf,
    size_t cap,
    const char *topic,
    const char *payload,
    size_t payload_len,
    uint8_t qos,
    uint16_t packet_id) {
    if (!buf || !topic || topic[0] == '\0' || qos > 1) return -1;
    if (!payload && payload_len > 0) return -1;

    size_t tlen = strlen(topic);
    size_t rem = 2u + tlen + (qos == 1 ? 2u : 0u) + payload_len;
    uint8_t rem_buf[4];
    int rem_bytes = encode_rem_len(rem_buf, sizeof(rem_buf), rem);
    if (rem_bytes < 0 || 1u + (size_t)rem_bytes + rem > cap) return -1;

    size_t pos = 0;
    buf[pos++] = (uint8_t)(0x30u | (qos == 1 ? 0x02u : 0x00u)); /* PUBLISH, retain=0 */
    memcpy(buf + pos, rem_buf, (size_t)rem_bytes);
    pos += (size_t)rem_bytes;

    if (write_mqtt_str(buf, cap, &pos, topic) < 0) return -1;
    if (qos == 1) {
        buf[pos++] = (uint8_t)((packet_id >> 8) & 0xFFu);
        buf[pos++] = (uint8_t)(packet_id & 0xFFu);
    }
    if (payload_len > 0) {
        memcpy(buf + pos, payload, payload_len);
        pos += payload_len;
    }
    return (int)pos;
}

int owl_mqtt_encode_pingreq(uint8_t *buf, size_t cap) {
    if (!buf || cap < 2) return -1;
    buf[0] = 0xC0u;
    buf[1] = 0x00u;
    return 2;
}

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
    uint32_t flags) {
    if (!buf || cap == 0 || !device || !boot_id || !kind || !unit) return -1;
    int n = snprintf(
        buf,
        cap,
        "{\"schema\":\"ts/v1/env\",\"device\":\"%s\",\"boot_id\":\"%s\","
        "\"seq\":%u,\"t_mono_ms\":%u,\"kind\":\"%s\",\"value\":%d,"
        "\"unit\":\"%s\",\"flags\":%u}",
        device,
        boot_id,
        (unsigned)seq,
        (unsigned)t_mono_ms,
        kind,
        (int)value,
        unit,
        (unsigned)flags);
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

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
    const char *reason) {
    if (!buf || cap == 0 || !device || !boot_id || !task || !reason) return -1;
    int n = snprintf(
        buf,
        cap,
        "{\"schema\":\"ts/v1/os\",\"device\":\"%s\",\"boot_id\":\"%s\","
        "\"seq\":%u,\"t_mono_ms\":%u,\"kind\":\"task_trace\",\"task\":\"%s\","
        "\"instance\":%u,\"release_ms\":%u,\"start_ms\":%u,\"finish_ms\":%u,"
        "\"due_ms\":%u,\"wait_ms\":%u,\"budget_ms\":%u,\"reason\":\"%s\"}",
        device,
        boot_id,
        (unsigned)seq,
        (unsigned)t_mono_ms,
        task,
        (unsigned)instance,
        (unsigned)release_ms,
        (unsigned)start_ms,
        (unsigned)finish_ms,
        (unsigned)due_ms,
        (unsigned)wait_ms,
        (unsigned)budget_ms,
        reason);
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

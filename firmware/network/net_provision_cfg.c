#include "net_provision_cfg.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void owl_net_config_init(owl_net_config_t *cfg) {
    if (!cfg) return;
    memset(cfg, 0, sizeof(*cfg));
    cfg->broker_port = OWL_NET_DEFAULT_MQTT_PORT;
    strncpy(cfg->device_id, OWL_NET_DEFAULT_DEVICE_ID, sizeof(cfg->device_id) - 1);
    cfg->valid = 0;
}

int owl_net_url_decode(const char *src, size_t src_len, char *dst, size_t dst_cap) {
    size_t i = 0;
    size_t o = 0;
    if (!dst || dst_cap == 0) return -1;
    if (!src && src_len > 0) return -1;

    while (i < src_len) {
        char c = src[i++];
        if (c == '+') {
            c = ' ';
        } else if (c == '%') {
            if (i + 1 >= src_len) return -1;
            int hi = hex_val(src[i]);
            int lo = hex_val(src[i + 1]);
            if (hi < 0 || lo < 0) return -1;
            c = (char)((hi << 4) | lo);
            i += 2;
        }
        if (c == '\r' || c == '\n' || c == '\0') {
            continue;
        }
        if (o + 1 >= dst_cap) return -1;
        dst[o++] = c;
    }
    dst[o] = '\0';
    return (int)o;
}

static int apply_kv(owl_net_config_t *out, const char *key, const char *val) {
    if (strcmp(key, "ssid") == 0) {
        if (strlen(val) >= sizeof(out->ssid)) return -1;
        strcpy(out->ssid, val);
    } else if (strcmp(key, "pass") == 0) {
        if (strlen(val) >= sizeof(out->password)) return -1;
        strcpy(out->password, val);
    } else if (strcmp(key, "broker") == 0) {
        if (strlen(val) >= sizeof(out->broker_host)) return -1;
        strcpy(out->broker_host, val);
    } else if (strcmp(key, "port") == 0) {
        if (val[0] == '\0') {
            out->broker_port = OWL_NET_DEFAULT_MQTT_PORT;
            return 0;
        }
        char *end = NULL;
        long p = strtol(val, &end, 10);
        if (!end || *end != '\0' || p < 1 || p > 65535) return -1;
        out->broker_port = (uint16_t)p;
    } else if (strcmp(key, "device") == 0) {
        if (val[0] != '\0') {
            if (strlen(val) >= sizeof(out->device_id)) return -1;
            strcpy(out->device_id, val);
        }
    } else if (strcmp(key, "user") == 0) {
        if (strlen(val) >= sizeof(out->mqtt_user)) return -1;
        strcpy(out->mqtt_user, val);
    } else if (strcmp(key, "mpass") == 0) {
        if (strlen(val) >= sizeof(out->mqtt_pass)) return -1;
        strcpy(out->mqtt_pass, val);
    }
    return 0;
}

int owl_net_parse_form_body(const char *body, size_t body_len, owl_net_config_t *out) {
    owl_net_config_t tmp;
    size_t pos = 0;
    if (!body || !out) return -1;

    owl_net_config_init(&tmp);

    while (pos < body_len) {
        size_t amp = pos;
        while (amp < body_len && body[amp] != '&') amp++;
        if (amp > pos) {
            size_t eq = pos;
            while (eq < amp && body[eq] != '=') eq++;
            if (eq < amp) {
                char key[32];
                char val[96];
                if (owl_net_url_decode(body + pos, eq - pos, key, sizeof(key)) < 0) return -1;
                if (owl_net_url_decode(body + eq + 1, amp - eq - 1, val, sizeof(val)) < 0) return -1;
                if (apply_kv(&tmp, key, val) < 0) return -1;
            }
        }
        pos = amp + 1;
    }

    if (tmp.ssid[0] == '\0' || tmp.broker_host[0] == '\0' || tmp.broker_port == 0) {
        return -1;
    }
    if (tmp.device_id[0] == '\0') {
        strncpy(tmp.device_id, OWL_NET_DEFAULT_DEVICE_ID, sizeof(tmp.device_id) - 1);
    }
    tmp.valid = 1;
    *out = tmp;
    return 0;
}

int owl_net_render_portal_html(char *buf, size_t cap, const owl_net_config_t *cur) {
    const char *ssid = (cur && cur->ssid[0]) ? cur->ssid : "";
    const char *broker = (cur && cur->broker_host[0]) ? cur->broker_host : "10.223.136.177";
    const char *device = (cur && cur->device_id[0]) ? cur->device_id : OWL_NET_DEFAULT_DEVICE_ID;
    unsigned port = (cur && cur->broker_port > 0) ? (unsigned)cur->broker_port : OWL_NET_DEFAULT_MQTT_PORT;
    if (!buf || cap == 0) return -1;

    int n = snprintf(
        buf,
        cap,
        "<!doctype html><html lang='zh-CN'><head><meta charset='utf-8'>"
        "<meta name='viewport' content='width=device-width,initial-scale=1'>"
        "<title>Thermo_Owl 配网</title>"
        "<style>body{font-family:sans-serif;max-width:420px;margin:24px auto;padding:0 16px;background:#f2f2f7;color:#1c1c1e}"
        "form{background:#fff;padding:20px;border-radius:16px;box-shadow:0 8px 24px rgba(0,0,0,.08)}"
        "label{display:block;font-size:13px;font-weight:600;margin:10px 0 4px}"
        "input{width:100%%;box-sizing:border-box;padding:10px;border:1px solid #d1d1d6;border-radius:10px;font-size:15px}"
        "button{width:100%%;margin-top:16px;padding:12px;border:0;border-radius:12px;background:#007aff;color:#fff;font-size:15px;font-weight:600}"
        "p{font-size:12px;color:#6e6e73}</style></head><body>"
        "<h2>Thermo_Owl 碰一碰配网</h2>"
        "<form method='POST' action='/provision'>"
        "<label>2.4GHz Wi-Fi 名称 (SSID)</label><input name='ssid' value='%s' required>"
        "<label>Wi-Fi 密码</label><input name='pass' type='password'>"
        "<label>局域网 MQTT Broker IP</label><input name='broker' value='%s' required>"
        "<label>MQTT 端口</label><input name='port' type='number' value='%u' min='1' max='65535'>"
        "<label>设备 ID</label><input name='device' value='%s'>"
        "<label>MQTT 用户名 (可选)</label><input name='user'>"
        "<label>MQTT 密码 (可选)</label><input name='mpass' type='password'>"
        "<button type='submit'>保存并连接局域网</button>"
        "<p>提示：Hi3861 仅支持 2.4GHz Wi-Fi；保存后将自动切换 STA 并连接 MQTT。</p>"
        "</form></body></html>",
        ssid,
        broker,
        port,
        device);
    if (n < 0 || (size_t)n >= cap) return -1;
    return n;
}

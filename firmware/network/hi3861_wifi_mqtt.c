#include "hi3861_wifi_mqtt.h"
#include "mqtt_v1_codec.h"

#ifdef THERMO_OWL_OPENHARMONY

#include <stdio.h>
#include <string.h>

#include <unistd.h>

#include "cmsis_os2.h"
#include "arpa/inet.h"
#include "lwip/netifapi.h"
#include "sys/socket.h"
#include "utils_file.h"
#include "wifi_device.h"
#include "wifi_hotspot.h"

extern int closesocket(int s);
#define owl_close(fd) closesocket(fd)
#define owl_htons(p)  ((uint16_t)(((uint16_t)(p) >> 8) | ((uint16_t)(p) << 8)))

#define OWL_CFG_FILE_PATH "owl_net.cfg"

static int g_mqtt_sock = -1;
static uint16_t g_pkt_id = 1;
static char g_http_rx[1024];
static char g_http_html[2048];
static uint8_t g_mqtt_pkt[512];

int owl_hi3861_net_load_config(owl_net_config_t *cfg) {
    if (!cfg) return -1;
    owl_net_config_init(cfg);
    int fd = UtilsFileOpen(OWL_CFG_FILE_PATH, O_RDONLY_FS, 0);
    if (fd < 0) return -1;
    int n = UtilsFileRead(fd, (char *)cfg, sizeof(*cfg));
    UtilsFileClose(fd);
    if (n != (int)sizeof(*cfg) || !cfg->valid || cfg->ssid[0] == '\0' || cfg->broker_host[0] == '\0') {
        owl_net_config_init(cfg);
        return -1;
    }
    return 0;
}

int owl_hi3861_net_save_config(const owl_net_config_t *cfg) {
    if (!cfg || !cfg->valid) return -1;
    UtilsFileDelete(OWL_CFG_FILE_PATH);
    int fd = UtilsFileOpen(OWL_CFG_FILE_PATH, O_RDWR_FS | O_CREAT_FS | O_TRUNC_FS, 0);
    if (fd < 0) return -1;
    int n = UtilsFileWrite(fd, (const char *)cfg, sizeof(*cfg));
    UtilsFileClose(fd);
    return (n == (int)sizeof(*cfg)) ? 0 : -1;
}

int owl_hi3861_net_start_softap_portal(const owl_net_config_t *cur, owl_net_config_t *out) {
    HotspotConfig ap_cfg;
    memset(&ap_cfg, 0, sizeof(ap_cfg));
    strncpy(ap_cfg.ssid, OWL_NET_DEFAULT_AP_SSID, sizeof(ap_cfg.ssid) - 1);
    ap_cfg.securityType = WIFI_SEC_TYPE_OPEN;
    ap_cfg.band = HOTSPOT_BAND_TYPE_2G;
    ap_cfg.channelNum = 6;
    if (SetHotspotConfig(&ap_cfg) != WIFI_SUCCESS || EnableHotspot() != WIFI_SUCCESS) {
        printf("[Thermo_Owl][NET] EnableHotspot failed\r\n");
        return -1;
    }
    osDelay(100);
    struct netif *ap = netifapi_netif_find("ap0");
    if (ap) {
        ip4_addr_t gw, ip, mask;
        IP4_ADDR(&gw, 192, 168, 4, 1);
        IP4_ADDR(&ip, 192, 168, 4, 1);
        IP4_ADDR(&mask, 255, 255, 255, 0);
        netifapi_netif_set_addr(ap, &ip, &mask, &gw);
        netifapi_dhcps_start(ap, 0, 0);
    }
    printf("[Thermo_Owl][NET] SoftAP %s ready at http://192.168.4.1\r\n", OWL_NET_DEFAULT_AP_SSID);

    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) return -1;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = owl_htons(80);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(listen_fd, 2) < 0) {
        owl_close(listen_fd);
        return -1;
    }

    int done = 0;
    while (!done) {
        int cli = accept(listen_fd, NULL, NULL);
        if (cli < 0) continue;
        int rlen = recv(cli, g_http_rx, sizeof(g_http_rx) - 1, 0);
        if (rlen > 0) {
            g_http_rx[rlen] = '\0';
            if (strncmp(g_http_rx, "POST /provision", 15) == 0) {
                char *body = strstr(g_http_rx, "\r\n\r\n");
                owl_net_config_t parsed;
                if (body && owl_net_parse_form_body(body + 4, strlen(body + 4), &parsed) == 0) {
                    owl_hi3861_net_save_config(&parsed);
                    if (out) *out = parsed;
                    const char *ok_resp =
                        "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n"
                        "<html><body><h3>配网成功！设备正在连接局域网…</h3></body></html>";
                    send(cli, ok_resp, strlen(ok_resp), 0);
                    done = 1;
                } else {
                    const char *bad_resp =
                        "HTTP/1.1 400 Bad Request\r\nConnection: close\r\n\r\nInvalid form";
                    send(cli, bad_resp, strlen(bad_resp), 0);
                }
            } else {
                int hlen = owl_net_render_portal_html(g_http_html, sizeof(g_http_html), cur);
                if (hlen > 0) {
                    char hdr[160];
                    int hdr_len = snprintf(
                        hdr, sizeof(hdr),
                        "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nContent-Length: %d\r\nConnection: close\r\n\r\n",
                        hlen);
                    send(cli, hdr, hdr_len, 0);
                    send(cli, g_http_html, hlen, 0);
                }
            }
        }
        owl_close(cli);
    }

    owl_close(listen_fd);
    DisableHotspot();
    return 0;
}

int owl_hi3861_net_connect_sta(const owl_net_config_t *cfg) {
    if (!cfg || !cfg->valid) return -1;
    if (EnableWifi() != WIFI_SUCCESS) return -1;
    WifiDeviceConfig sta_cfg;
    memset(&sta_cfg, 0, sizeof(sta_cfg));
    strncpy(sta_cfg.ssid, cfg->ssid, sizeof(sta_cfg.ssid) - 1);
    strncpy(sta_cfg.preSharedKey, cfg->password, sizeof(sta_cfg.preSharedKey) - 1);
    sta_cfg.securityType = cfg->password[0] ? WIFI_SEC_TYPE_PSK : WIFI_SEC_TYPE_OPEN;
    int net_id = 0;
    if (AddDeviceConfig(&sta_cfg, &net_id) != WIFI_SUCCESS) return -1;
    if (ConnectTo(net_id) != WIFI_SUCCESS) return -1;
    osDelay(200);
    struct netif *sta = netifapi_netif_find("wlan0");
    if (sta) {
        netifapi_dhcp_start(sta);
    }
    osDelay(300);
    printf("[Thermo_Owl][NET] STA connecting to %s\r\n", cfg->ssid);
    return 0;
}

int owl_hi3861_mqtt_connect(const owl_net_config_t *cfg) {
    if (!cfg || !cfg->valid) return -1;
    owl_hi3861_mqtt_close();
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = owl_htons(cfg->broker_port);
    addr.sin_addr.s_addr = inet_addr(cfg->broker_host);
    if (connect(s, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        owl_close(s);
        return -1;
    }
    int len = owl_mqtt_encode_connect(g_mqtt_pkt, sizeof(g_mqtt_pkt), cfg->device_id, cfg->mqtt_user, cfg->mqtt_pass, 30);
    if (len < 0 || send(s, g_mqtt_pkt, len, 0) != len) {
        owl_close(s);
        return -1;
    }
    g_mqtt_sock = s;
    return 0;
}

int owl_hi3861_mqtt_publish(const char *topic, const char *payload, size_t payload_len, uint8_t qos) {
    if (g_mqtt_sock < 0) return -1;
    uint16_t pid = g_pkt_id++;
    if (g_pkt_id == 0) g_pkt_id = 1;
    int len = owl_mqtt_encode_publish(g_mqtt_pkt, sizeof(g_mqtt_pkt), topic, payload, payload_len, qos, pid);
    if (len < 0) return -1;
    return (send(g_mqtt_sock, g_mqtt_pkt, len, 0) == len) ? 0 : -1;
}

void owl_hi3861_mqtt_ping(void) {
    if (g_mqtt_sock < 0) return;
    uint8_t pkt[2];
    if (owl_mqtt_encode_pingreq(pkt, sizeof(pkt)) == 2) {
        send(g_mqtt_sock, pkt, 2, 0);
    }
}

void owl_hi3861_mqtt_close(void) {
    if (g_mqtt_sock >= 0) {
        owl_close(g_mqtt_sock);
        g_mqtt_sock = -1;
    }
}

#else /* Host stub */

int owl_hi3861_net_load_config(owl_net_config_t *cfg) { (void)cfg; return -1; }
int owl_hi3861_net_save_config(const owl_net_config_t *cfg) { (void)cfg; return -1; }
int owl_hi3861_net_start_softap_portal(const owl_net_config_t *cur, owl_net_config_t *out) { (void)cur; (void)out; return -1; }
int owl_hi3861_net_connect_sta(const owl_net_config_t *cfg) { (void)cfg; return -1; }
int owl_hi3861_mqtt_connect(const owl_net_config_t *cfg) { (void)cfg; return -1; }
int owl_hi3861_mqtt_publish(const char *topic, const char *payload, size_t payload_len, uint8_t qos) { (void)topic; (void)payload; (void)payload_len; (void)qos; return -1; }
void owl_hi3861_mqtt_ping(void) {}
void owl_hi3861_mqtt_close(void) {}

#endif

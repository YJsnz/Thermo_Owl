#include "hi3861_wifi_mqtt.h"
#include "mqtt_v1_codec.h"
#include "owl_shared_state.h"
#include "osal.h"

#ifdef THERMO_OWL_OPENHARMONY

#include <stdio.h>
#include <string.h>

#include <unistd.h>

#include "cmsis_os2.h"
#include "arpa/inet.h"
#include "lwip/netifapi.h"
#include "sys/socket.h"
#include "sys/time.h"
#include "utils_file.h"
#include "wifi_device.h"
#include "wifi_hotspot.h"

extern int closesocket(int s);
extern void LOS_GetCpuCycle(uint32_t *cntHi, uint32_t *cntLo);
#define owl_close(fd) closesocket(fd)
#define owl_htons(p)  ((uint16_t)(((uint16_t)(p) >> 8) | ((uint16_t)(p) << 8)))

#define OWL_CFG_FILE_PATH   "owl_net.cfg"
#define OWL_CFG_SLOT_A_PATH "owl_net_a.cfg"
#define OWL_CFG_SLOT_B_PATH "owl_net_b.cfg"
#define OWL_CFG_SLOT_MAGIC  0x4F574C31u
#define OWL_PORTAL_TIMEOUT_MS 180000u

typedef struct {
    uint32_t magic;
    uint32_t gen;
    owl_net_config_t cfg;
    uint32_t checksum;
} owl_cfg_slot_t;

typedef struct {
    uint8_t active;
    uint8_t is_fresh;
    uint32_t env_seq;
    uint32_t src_seq;
    uint32_t t_mono_ms;
    int32_t value;
    uint32_t flags;
} owl_pending_env_t;

typedef struct {
    uint8_t active;
    uint32_t os_seq;
    uint32_t t_msg;
    owl_os_trace_snapshot_t trace;
} owl_pending_os_t;

static uint32_t owl_cfg_checksum(const owl_cfg_slot_t *slot) {
    const uint8_t *bytes = (const uint8_t *)slot;
    size_t n = offsetof(owl_cfg_slot_t, checksum);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; ++i) {
        h ^= (uint32_t)bytes[i];
        h *= 16777619u;
    }
    return h;
}

static int owl_cfg_read_slot(const char *path, owl_cfg_slot_t *out) {
    int fd = UtilsFileOpen(path, O_RDONLY_FS, 0);
    if (fd < 0) return -1;
    int n = UtilsFileRead(fd, (char *)out, sizeof(*out));
    UtilsFileClose(fd);
    if (n != (int)sizeof(*out)) return -1;
    if (out->magic != OWL_CFG_SLOT_MAGIC) return -1;
    if (out->checksum != owl_cfg_checksum(out)) return -1;
    if (!out->cfg.valid || out->cfg.ssid[0] == '\0' || out->cfg.broker_host[0] == '\0') return -1;
    return 0;
}

static int g_mqtt_sock = -1;
static uint16_t g_pkt_id = 1;
static char g_http_rx[1024];
static char g_http_html[2048];
static uint8_t g_mqtt_pkt[512];
static WifiEvent g_wifi_ev;
static owl_net_config_t g_thread_cfg;
static volatile int g_net_stop_req = 0;
static volatile int g_net_running = 0;

static void on_hotspot_state_changed(int state) {
    printf("[Thermo_Owl][NET] Hotspot state=%d\r\n", state);
}

static void on_hotspot_sta_join(StationInfo *info) {
    (void)info;
    printf("[Thermo_Owl][NET] Client joined SoftAP\r\n");
}

static void on_hotspot_sta_leave(StationInfo *info) {
    (void)info;
    printf("[Thermo_Owl][NET] Client left SoftAP\r\n");
}

int owl_hi3861_net_load_config(owl_net_config_t *cfg) {
    if (!cfg) return -1;
    owl_net_config_init(cfg);
    owl_cfg_slot_t sa, sb;
    int ok_a = (owl_cfg_read_slot(OWL_CFG_SLOT_A_PATH, &sa) == 0);
    int ok_b = (owl_cfg_read_slot(OWL_CFG_SLOT_B_PATH, &sb) == 0);
    if (ok_a && ok_b) {
        *cfg = (sb.gen >= sa.gen) ? sb.cfg : sa.cfg;
        return 0;
    }
    if (ok_a) { *cfg = sa.cfg; return 0; }
    if (ok_b) { *cfg = sb.cfg; return 0; }
    /* Legacy single-file fallback for already-provisioned devices. */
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
    /* Dual-slot A/B commit: never delete the currently valid slot. */
    owl_cfg_slot_t sa, sb;
    int ok_a = (owl_cfg_read_slot(OWL_CFG_SLOT_A_PATH, &sa) == 0);
    int ok_b = (owl_cfg_read_slot(OWL_CFG_SLOT_B_PATH, &sb) == 0);
    const char *target = OWL_CFG_SLOT_A_PATH;
    uint32_t next_gen = 1u;
    if (ok_a && ok_b) {
        if (sa.gen >= sb.gen) {
            target = OWL_CFG_SLOT_B_PATH;
            next_gen = sa.gen + 1u;
        } else {
            target = OWL_CFG_SLOT_A_PATH;
            next_gen = sb.gen + 1u;
        }
    } else if (ok_a) {
        target = OWL_CFG_SLOT_B_PATH;
        next_gen = sa.gen + 1u;
    } else if (ok_b) {
        target = OWL_CFG_SLOT_A_PATH;
        next_gen = sb.gen + 1u;
    }
    owl_cfg_slot_t next;
    memset(&next, 0, sizeof(next));
    next.magic = OWL_CFG_SLOT_MAGIC;
    next.gen = next_gen;
    next.cfg = *cfg;
    next.checksum = owl_cfg_checksum(&next);

    UtilsFileDelete(target);
    int fd = UtilsFileOpen(target, O_RDWR_FS | O_CREAT_FS | O_TRUNC_FS, 0);
    if (fd < 0) return -1;
    int n = UtilsFileWrite(fd, (const char *)&next, sizeof(next));
    UtilsFileClose(fd);
    return (n == (int)sizeof(next)) ? 0 : -1;
}

static int owl_set_sock_timeout(int fd, int sec) {
    struct timeval tv;
    tv.tv_sec = sec;
    tv.tv_usec = 0;
    if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv)) != 0) return -1;
    if (setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv)) != 0) return -1;
    return 0;
}

static int owl_recv_exact(int fd, uint8_t *buf, size_t len) {
    size_t got = 0u;
    while (got < len) {
        if (g_net_stop_req) return -1;
        int n = recv(fd, buf + got, len - got, 0);
        if (n <= 0) return -1;
        got += (size_t)n;
    }
    return 0;
}

int owl_hi3861_net_start_softap_portal(const owl_net_config_t *cur, owl_net_config_t *out) {
    if (g_net_stop_req) return -1;
    memset(&g_wifi_ev, 0, sizeof(g_wifi_ev));
    g_wifi_ev.OnHotspotStateChanged = on_hotspot_state_changed;
    g_wifi_ev.OnHotspotStaJoin = on_hotspot_sta_join;
    g_wifi_ev.OnHotspotStaLeave = on_hotspot_sta_leave;
    WifiErrorCode err = RegisterWifiEvent(&g_wifi_ev);
    printf("[Thermo_Owl][NET] RegisterWifiEvent rc=%d\r\n", (int)err);

    HotspotConfig ap_cfg;
    memset(&ap_cfg, 0, sizeof(ap_cfg));
    strncpy(ap_cfg.ssid, OWL_NET_DEFAULT_AP_SSID, sizeof(ap_cfg.ssid) - 1);
#ifdef THERMO_OWL_AP_PSK
    strncpy(ap_cfg.preSharedKey, THERMO_OWL_AP_PSK, sizeof(ap_cfg.preSharedKey) - 1);
#else
    {
        unsigned char mac[WIFI_MAC_LEN];
        memset(mac, 0, sizeof(mac));
        if (GetDeviceMacAddress(mac) != WIFI_SUCCESS) {
            printf("[Thermo_Owl][NET] SoftAP disabled: no THERMO_OWL_AP_PSK or MAC\r\n");
            return -1;
        }
        snprintf(ap_cfg.preSharedKey, sizeof(ap_cfg.preSharedKey),
                 "TO-%02X%02X%02X%02X%02X%02X",
                 mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    }
#endif
    ap_cfg.securityType = WIFI_SEC_TYPE_PSK;
    ap_cfg.band = HOTSPOT_BAND_TYPE_2G;
    ap_cfg.channelNum = 7;

    err = SetHotspotConfig(&ap_cfg);
    printf("[Thermo_Owl][NET] SetHotspotConfig rc=%d\r\n", (int)err);
    if (err != WIFI_SUCCESS) return -1;

    err = EnableHotspot();
    printf("[Thermo_Owl][NET] EnableHotspot rc=%d\r\n", (int)err);
    if (err != WIFI_SUCCESS) return -1;

    osDelay(100);
    struct netif *ap = netifapi_netif_find("ap0");
    if (ap) {
        ip4_addr_t gw, ip, mask;
        IP4_ADDR(&gw, 192, 168, 4, 1);
        IP4_ADDR(&ip, 192, 168, 4, 1);
        IP4_ADDR(&mask, 255, 255, 255, 0);
        err_t r1 = netifapi_netif_set_addr(ap, &ip, &mask, &gw);
        err_t r2 = netifapi_dhcps_start(ap, 0, 0);
        printf("[Thermo_Owl][NET] ap0 set_addr=%d dhcps_start=%d\r\n", (int)r1, (int)r2);
    }
    printf("[Thermo_Owl][NET] SoftAP %s ready at http://192.168.4.1 (timeout %us)\r\n",
           OWL_NET_DEFAULT_AP_SSID, (unsigned)(OWL_PORTAL_TIMEOUT_MS / 1000u));

    int listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (listen_fd < 0) {
        DisableHotspot();
        return -1;
    }
    if (owl_set_sock_timeout(listen_fd, 1) != 0) {
        owl_close(listen_fd);
        DisableHotspot();
        return -1;
    }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = owl_htons(80);
    addr.sin_addr.s_addr = INADDR_ANY;
    if (bind(listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(listen_fd, 2) < 0) {
        owl_close(listen_fd);
        DisableHotspot();
        return -1;
    }

    int done = 0;
    uint32_t portal_t0 = osal_time_now_ms();
    while (!done && !g_net_stop_req && (uint32_t)(osal_time_now_ms() - portal_t0) < OWL_PORTAL_TIMEOUT_MS) {
        int cli = accept(listen_fd, NULL, NULL);
        if (cli < 0) continue;
        if (owl_set_sock_timeout(cli, 2) != 0) {
            owl_close(cli);
            continue;
        }
        int rlen = recv(cli, g_http_rx, sizeof(g_http_rx) - 1, 0);
        if (rlen > 0) {
            g_http_rx[rlen] = '\0';
            if (strncmp(g_http_rx, "POST /provision", 15) == 0) {
                char *body = strstr(g_http_rx, "\r\n\r\n");
                owl_net_config_t parsed;
                if (body && owl_net_parse_form_body(body + 4, strlen(body + 4), &parsed) == 0) {
                    if (owl_hi3861_net_save_config(&parsed) != 0) {
                        const char *err_resp =
                            "HTTP/1.1 500 Internal Server Error\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n"
                            "<html><body><h3>保存配网失败，请重试</h3></body></html>";
                        send(cli, err_resp, strlen(err_resp), 0);
                    } else {
                        if (out) *out = parsed;
                        const char *ok_resp =
                            "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n"
                            "<html><body><h3>配网成功！设备正在连接局域网…</h3></body></html>";
                        send(cli, ok_resp, strlen(ok_resp), 0);
                        done = 1;
                    }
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
    return done ? 0 : -1;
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
    if (!cfg || !cfg->valid || g_net_stop_req) return -1;
    owl_hi3861_mqtt_close();
    int s = socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0) return -1;
    if (owl_set_sock_timeout(s, 2) != 0) {
        owl_close(s);
        return -1;
    }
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
    /* Loop exact read for MQTT 3.1.1 CONNACK (0x20 0x02 <sp> <rc=0x00>) to handle TCP fragmentation. */
    uint8_t ack[4];
    if (owl_recv_exact(s, ack, sizeof(ack)) != 0 ||
        ack[0] != 0x20u || ack[1] != 0x02u || ack[3] != 0x00u) {
        printf("[Thermo_Owl][NET] MQTT CONNACK rejected/timeout rc=%u\r\n",
               (unsigned)ack[3]);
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
    if (len < 0 || send(g_mqtt_sock, g_mqtt_pkt, len, 0) != len) return -1;
    if (qos == 1u) {
        /* Read MQTT fixed header via owl_recv_exact so 2-byte PINGRESP never shifts 4-byte PUBACK. */
        uint8_t hdr[2];
        int tries = 0;
        while (tries < 4) {
            if (owl_recv_exact(g_mqtt_sock, hdr, sizeof(hdr)) != 0) {
                return -1;
            }
            if (hdr[0] == 0xD0u && hdr[1] == 0x00u) {
                tries++;
                continue;
            }
            if (hdr[0] == 0x40u && hdr[1] == 0x02u) {
                uint8_t pid_b[2];
                if (owl_recv_exact(g_mqtt_sock, pid_b, sizeof(pid_b)) != 0) {
                    return -1;
                }
                if (pid_b[0] == (uint8_t)((pid >> 8) & 0xFFu) &&
                    pid_b[1] == (uint8_t)(pid & 0xFFu)) {
                    return 0;
                }
                return -1;
            }
            return -1;
        }
        return -1;
    }
    return 0;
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

static int publish_env_metric(const char *device, const char *boot_id,
                              uint32_t seq, uint32_t t_mono_ms,
                              const char *kind, int32_t value,
                              const char *unit, uint32_t flags,
                              char *topic, size_t topic_cap,
                              char *json, size_t json_cap) {
    int tlen = snprintf(topic, topic_cap, "ts/v1/%s/env", device);
    if (tlen <= 0 || (size_t)tlen >= topic_cap) return -1;
    int32_t v = (flags & 1u) ? 0 : value;
    int jlen = owl_mqtt_format_env_json(
        json, json_cap, device, boot_id, seq, t_mono_ms, kind, v, unit, flags);
    if (jlen <= 0) return -1;
    return owl_hi3861_mqtt_publish(topic, json, (size_t)jlen, 1u);
}

static void owl_net_thread_entry(void *arg) {
    (void)arg;
    osDelay(200);
    printf("[Thermo_Owl][NET] OwlNetTask started\r\n");

    if (owl_hi3861_net_load_config(&g_thread_cfg) != 0) {
#ifdef THERMO_OWL_ENABLE_SOFTAP_PORTAL
        printf("[Thermo_Owl][NET] No saved Wi-Fi config; starting SoftAP portal\r\n");
        if (owl_hi3861_net_start_softap_portal(&g_thread_cfg, &g_thread_cfg) != 0 || g_net_stop_req) {
            owl_hi3861_mqtt_close();
            g_net_running = 0;
            return;
        }
#else
        printf("[Thermo_Owl][NET] No saved Wi-Fi config and SoftAP portal disabled by build config\r\n");
        g_net_running = 0;
        return;
#endif
    }

    uint32_t cyc_hi = 0u, cyc_lo = 0u;
    LOS_GetCpuCycle(&cyc_hi, &cyc_lo);
    static uint32_t s_boot_nonce = 0u;
    s_boot_nonce++;
    uint32_t entropy = cyc_lo ^ cyc_hi ^ (osKernelGetTickCount() * 2654435761u) ^ (uint32_t)(uintptr_t)&s_boot_nonce ^ s_boot_nonce;
    char boot_id[32];
    snprintf(boot_id, sizeof(boot_id), "hi3861-%08lx", (unsigned long)entropy);

    int sta_ok = 0;
    int mqtt_ok = 0;
    uint32_t env_seq = 0u;
    uint32_t os_seq = 0u;
    uint32_t last_os_trace_seq = 0u;
    uint32_t last_pub_temp_seq = 0u;
    uint32_t last_pub_rh_seq = 0u;
    uint32_t last_pub_bh_seq = 0u;
    owl_pending_env_t p_temp, p_rh, p_bh;
    owl_pending_os_t p_os;
    memset(&p_temp, 0, sizeof(p_temp));
    memset(&p_rh, 0, sizeof(p_rh));
    memset(&p_bh, 0, sizeof(p_bh));
    memset(&p_os, 0, sizeof(p_os));
    uint32_t last_temp_stale_ms = 0u;
    uint32_t last_rh_stale_ms = 0u;
    uint32_t last_bh_stale_ms = 0u;
    uint32_t last_mono_ms = 0u;
    uint32_t ping_ticks = 0u;
    static char topic[96];
    static char json[320];

    while (!g_net_stop_req) {
        if (!sta_ok) {
            if (owl_hi3861_net_connect_sta(&g_thread_cfg) == 0) {
                sta_ok = 1;
            } else {
                osDelay(300);
                continue;
            }
        }
        if (!mqtt_ok) {
            if (owl_hi3861_mqtt_connect(&g_thread_cfg) == 0) {
                printf("[Thermo_Owl][NET] MQTT connected %s:%u boot_id=%s\r\n",
                       g_thread_cfg.broker_host, (unsigned)g_thread_cfg.broker_port, boot_id);
                mqtt_ok = 1;
                ping_ticks = 0u;
            } else {
                osDelay(300);
                continue;
            }
        }

        owl_sensor_snapshot_t snap;
        memset(&snap, 0, sizeof(snap));
        (void)owl_shared_read_sensor(&snap);

        uint32_t now_ms = osal_time_now_ms();
        if (now_ms < last_mono_ms) now_ms = last_mono_ms;
        last_mono_ms = now_ms;

        int dht_stale = (!snap.dht_ever_valid || (uint32_t)(now_ms - snap.dht_ts_ms) > 6000u);
        int bh_stale  = (!snap.bh_ever_valid  || (uint32_t)(now_ms - snap.bh_ts_ms) > 6000u);
        uint32_t dht_flags = (snap.valid & OWL_SENSOR_VALID_DHT) ? (dht_stale ? 2u : 0u)
                           : (snap.dht_ever_valid ? 2u : 1u);
        uint32_t bh_flags  = (snap.valid & OWL_SENSOR_VALID_BH)  ? (bh_stale ? 2u : 0u)
                           : (snap.bh_ever_valid  ? 2u : 1u);

        int32_t temp_cc = snap.temp_mc / 10;
        if (temp_cc < -4000 || temp_cc > 12500) {
            dht_flags = 1u;
            temp_cc = 0;
        }
        int32_t rh_pct = (int32_t)(snap.rh_permil / 10u);
        if (rh_pct < 0 || rh_pct > 100) {
            dht_flags = 1u;
            rh_pct = 0;
        }
        int32_t lux = (int32_t)snap.lux;
        if (lux < 0 || lux > 65535) {
            bh_flags = 1u;
            lux = 0;
        }

        int pub_err = 0;
        /* Freeze full (env_seq, src_seq, t_mono_ms, value, flags) per channel until PUBACK succeeds. */
        if (!p_temp.active) {
            int temp_fresh = (snap.dht_seq != 0u && snap.dht_seq != last_pub_temp_seq);
            if (temp_fresh || (dht_stale && (uint32_t)(now_ms - last_temp_stale_ms) >= 5000u)) {
                p_temp.active = 1u;
                p_temp.is_fresh = (uint8_t)(temp_fresh ? 1u : 0u);
                p_temp.env_seq = env_seq++;
                p_temp.src_seq = temp_fresh ? snap.dht_seq : 0u;
                p_temp.t_mono_ms = (temp_fresh && snap.dht_ts_ms <= now_ms) ? snap.dht_ts_ms : now_ms;
                p_temp.value = temp_cc;
                p_temp.flags = dht_flags;
            }
        }
        if (p_temp.active) {
            if (publish_env_metric(g_thread_cfg.device_id, boot_id, p_temp.env_seq, p_temp.t_mono_ms,
                                   "air_temperature", p_temp.value, "centi_celsius", p_temp.flags,
                                   topic, sizeof(topic), json, sizeof(json)) == 0) {
                if (p_temp.is_fresh) last_pub_temp_seq = p_temp.src_seq;
                else last_temp_stale_ms = now_ms;
                p_temp.active = 0u;
            } else {
                pub_err = 1;
            }
        }

        if (!pub_err && !p_rh.active) {
            int rh_fresh = (snap.dht_seq != 0u && snap.dht_seq != last_pub_rh_seq);
            if (rh_fresh || (dht_stale && (uint32_t)(now_ms - last_rh_stale_ms) >= 5000u)) {
                p_rh.active = 1u;
                p_rh.is_fresh = (uint8_t)(rh_fresh ? 1u : 0u);
                p_rh.env_seq = env_seq++;
                p_rh.src_seq = rh_fresh ? snap.dht_seq : 0u;
                p_rh.t_mono_ms = (rh_fresh && snap.dht_ts_ms <= now_ms) ? snap.dht_ts_ms : now_ms;
                p_rh.value = rh_pct;
                p_rh.flags = dht_flags;
            }
        }
        if (!pub_err && p_rh.active) {
            if (publish_env_metric(g_thread_cfg.device_id, boot_id, p_rh.env_seq, p_rh.t_mono_ms,
                                   "humidity", p_rh.value, "percent_rh", p_rh.flags,
                                   topic, sizeof(topic), json, sizeof(json)) == 0) {
                if (p_rh.is_fresh) last_pub_rh_seq = p_rh.src_seq;
                else last_rh_stale_ms = now_ms;
                p_rh.active = 0u;
            } else {
                pub_err = 1;
            }
        }

        if (!pub_err && !p_bh.active) {
            int bh_fresh = (snap.bh_seq != 0u && snap.bh_seq != last_pub_bh_seq);
            if (bh_fresh || (bh_stale && (uint32_t)(now_ms - last_bh_stale_ms) >= 5000u)) {
                p_bh.active = 1u;
                p_bh.is_fresh = (uint8_t)(bh_fresh ? 1u : 0u);
                p_bh.env_seq = env_seq++;
                p_bh.src_seq = bh_fresh ? snap.bh_seq : 0u;
                p_bh.t_mono_ms = (bh_fresh && snap.bh_ts_ms <= now_ms) ? snap.bh_ts_ms : now_ms;
                p_bh.value = lux;
                p_bh.flags = bh_flags;
            }
        }
        if (!pub_err && p_bh.active) {
            if (publish_env_metric(g_thread_cfg.device_id, boot_id, p_bh.env_seq, p_bh.t_mono_ms,
                                   "illuminance", p_bh.value, "lux", p_bh.flags,
                                   topic, sizeof(topic), json, sizeof(json)) == 0) {
                if (p_bh.is_fresh) last_pub_bh_seq = p_bh.src_seq;
                else last_bh_stale_ms = now_ms;
                p_bh.active = 0u;
            } else {
                pub_err = 1;
            }
        }

        if (pub_err) {
            owl_hi3861_mqtt_close();
            mqtt_ok = 0;
            osDelay(200);
            continue;
        }

        if (!p_os.active) {
            owl_os_trace_snapshot_t tr;
            memset(&tr, 0, sizeof(tr));
            if (owl_shared_read_os_trace(&tr) == OWL_OK && tr.valid && tr.seq != last_os_trace_seq) {
                uint32_t t_msg = osal_time_now_ms();
                if (t_msg < last_mono_ms) t_msg = last_mono_ms;
                if (tr.release_ms > t_msg) tr.release_ms = t_msg;
                if (tr.start_ms < tr.release_ms) tr.start_ms = tr.release_ms;
                if (tr.start_ms > t_msg) tr.start_ms = t_msg;
                if (tr.finish_ms < tr.start_ms) tr.finish_ms = tr.start_ms;
                if (tr.finish_ms > t_msg) tr.finish_ms = t_msg;
                tr.wait_ms = tr.start_ms - tr.release_ms;
                last_mono_ms = t_msg;
                p_os.active = 1u;
                p_os.os_seq = os_seq++;
                p_os.t_msg = t_msg;
                p_os.trace = tr;
            }
        }
        if (p_os.active) {
            int otlen = snprintf(topic, sizeof(topic), "ts/v1/%s/os", g_thread_cfg.device_id);
            if (otlen > 0 && (size_t)otlen < sizeof(topic)) {
                int ojlen = owl_mqtt_format_os_json(
                    json, sizeof(json), g_thread_cfg.device_id, boot_id,
                    p_os.os_seq, p_os.t_msg, p_os.trace.task, p_os.trace.instance,
                    p_os.trace.release_ms, p_os.trace.start_ms, p_os.trace.finish_ms, p_os.trace.due_ms,
                    p_os.trace.wait_ms, p_os.trace.budget_ms, p_os.trace.reason);
                if (ojlen > 0 && owl_hi3861_mqtt_publish(topic, json, (size_t)ojlen, 1u) == 0) {
                    last_os_trace_seq = p_os.trace.seq;
                    p_os.active = 0u;
                } else {
                    owl_hi3861_mqtt_close();
                    mqtt_ok = 0;
                    osDelay(200);
                    continue;
                }
            }
        }

        if (++ping_ticks >= 10u) {
            ping_ticks = 0u;
            owl_hi3861_mqtt_ping();
        }
        osDelay(200);
    }
    owl_hi3861_mqtt_close();
    g_net_running = 0;
}

void owl_hi3861_net_start_thread(void) {
    if (g_net_running) return;
    g_net_stop_req = 0;
    g_net_running = 1;
    osThreadAttr_t attr;
    memset(&attr, 0, sizeof(attr));
    attr.name = "OwlNetTask";
    attr.stack_size = 4096u;
    attr.priority = osPriorityNormal;
    if (osThreadNew(owl_net_thread_entry, NULL, &attr) == NULL) {
        g_net_running = 0;
        printf("[Thermo_Owl][NET] Failed to create OwlNetTask\r\n");
    }
}

int owl_hi3861_net_stop_thread(void) {
    g_net_stop_req = 1;
    /* Do not close g_mqtt_sock from another thread; OwlNetTask owns and closes it on exit. */
    for (int i = 0; i < 50 && g_net_running; ++i) {
        osDelay(10);
    }
    return g_net_running ? -1 : 0;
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
void owl_hi3861_net_start_thread(void) {}
int owl_hi3861_net_stop_thread(void) { return 0; }

#endif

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

#define OWL_CFG_FILE_PATH "owl_net.cfg"
#define OWL_CFG_TMP_PATH  "owl_net.tmp"
#define OWL_PORTAL_TIMEOUT_MS 180000u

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
    /* Write and verify temp file first so a write failure never destroys the previous valid config. */
    UtilsFileDelete(OWL_CFG_TMP_PATH);
    int tfd = UtilsFileOpen(OWL_CFG_TMP_PATH, O_RDWR_FS | O_CREAT_FS | O_TRUNC_FS, 0);
    if (tfd < 0) return -1;
    int tn = UtilsFileWrite(tfd, (const char *)cfg, sizeof(*cfg));
    UtilsFileClose(tfd);
    if (tn != (int)sizeof(*cfg)) {
        UtilsFileDelete(OWL_CFG_TMP_PATH);
        return -1;
    }
    UtilsFileDelete(OWL_CFG_FILE_PATH);
    int fd = UtilsFileOpen(OWL_CFG_FILE_PATH, O_RDWR_FS | O_CREAT_FS | O_TRUNC_FS, 0);
    if (fd < 0) {
        UtilsFileDelete(OWL_CFG_TMP_PATH);
        return -1;
    }
    int n = UtilsFileWrite(fd, (const char *)cfg, sizeof(*cfg));
    UtilsFileClose(fd);
    UtilsFileDelete(OWL_CFG_TMP_PATH);
    return (n == (int)sizeof(*cfg)) ? 0 : -1;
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
    strncpy(ap_cfg.preSharedKey, OWL_NET_DEFAULT_AP_PSK, sizeof(ap_cfg.preSharedKey) - 1);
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
        printf("[Thermo_Owl][NET] No saved Wi-Fi config; starting SoftAP portal\r\n");
        if (owl_hi3861_net_start_softap_portal(&g_thread_cfg, &g_thread_cfg) != 0 || g_net_stop_req) {
            owl_hi3861_mqtt_close();
            g_net_running = 0;
            return;
        }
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
    uint32_t temp_pending_env_seq = 0u;
    uint32_t rh_pending_env_seq = 0u;
    uint32_t bh_pending_env_seq = 0u;
    uint32_t os_pending_seq = 0u;
    uint8_t temp_has_pending = 0u;
    uint8_t rh_has_pending = 0u;
    uint8_t bh_has_pending = 0u;
    uint8_t os_has_pending = 0u;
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
        /* Reuse pending env_seq on retry so server deduplicates lost-PUBACK retransmits. */
        int temp_fresh = (snap.dht_seq != 0u && snap.dht_seq != last_pub_temp_seq);
        if (temp_fresh || (dht_stale && (uint32_t)(now_ms - last_temp_stale_ms) >= 5000u)) {
            uint32_t t_temp = (temp_fresh && snap.dht_ts_ms <= now_ms) ? snap.dht_ts_ms : now_ms;
            if (!temp_has_pending) {
                temp_pending_env_seq = env_seq++;
                temp_has_pending = 1u;
            }
            if (publish_env_metric(g_thread_cfg.device_id, boot_id, temp_pending_env_seq, t_temp,
                                   "air_temperature", temp_cc, "centi_celsius", dht_flags,
                                   topic, sizeof(topic), json, sizeof(json)) == 0) {
                temp_has_pending = 0u;
                if (temp_fresh) last_pub_temp_seq = snap.dht_seq;
                if (dht_stale) last_temp_stale_ms = now_ms;
            } else {
                pub_err = 1;
            }
        }

        int rh_fresh = (snap.dht_seq != 0u && snap.dht_seq != last_pub_rh_seq);
        if (!pub_err && (rh_fresh || (dht_stale && (uint32_t)(now_ms - last_rh_stale_ms) >= 5000u))) {
            uint32_t t_rh = (rh_fresh && snap.dht_ts_ms <= now_ms) ? snap.dht_ts_ms : now_ms;
            if (!rh_has_pending) {
                rh_pending_env_seq = env_seq++;
                rh_has_pending = 1u;
            }
            if (publish_env_metric(g_thread_cfg.device_id, boot_id, rh_pending_env_seq, t_rh,
                                   "humidity", rh_pct, "percent_rh", dht_flags,
                                   topic, sizeof(topic), json, sizeof(json)) == 0) {
                rh_has_pending = 0u;
                if (rh_fresh) last_pub_rh_seq = snap.dht_seq;
                if (dht_stale) last_rh_stale_ms = now_ms;
            } else {
                pub_err = 1;
            }
        }

        int bh_fresh = (snap.bh_seq != 0u && snap.bh_seq != last_pub_bh_seq);
        if (!pub_err && (bh_fresh || (bh_stale && (uint32_t)(now_ms - last_bh_stale_ms) >= 5000u))) {
            uint32_t t_bh = (bh_fresh && snap.bh_ts_ms <= now_ms) ? snap.bh_ts_ms : now_ms;
            if (!bh_has_pending) {
                bh_pending_env_seq = env_seq++;
                bh_has_pending = 1u;
            }
            if (publish_env_metric(g_thread_cfg.device_id, boot_id, bh_pending_env_seq, t_bh,
                                   "illuminance", lux, "lux", bh_flags,
                                   topic, sizeof(topic), json, sizeof(json)) == 0) {
                bh_has_pending = 0u;
                if (bh_fresh) last_pub_bh_seq = snap.bh_seq;
                if (bh_stale) last_bh_stale_ms = now_ms;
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

            int otlen = snprintf(topic, sizeof(topic), "ts/v1/%s/os", g_thread_cfg.device_id);
            if (otlen > 0 && (size_t)otlen < sizeof(topic)) {
                if (!os_has_pending) {
                    os_pending_seq = os_seq++;
                    os_has_pending = 1u;
                }
                int ojlen = owl_mqtt_format_os_json(
                    json, sizeof(json), g_thread_cfg.device_id, boot_id,
                    os_pending_seq, t_msg, tr.task, tr.instance,
                    tr.release_ms, tr.start_ms, tr.finish_ms, tr.due_ms,
                    tr.wait_ms, tr.budget_ms, tr.reason);
                if (ojlen > 0 && owl_hi3861_mqtt_publish(topic, json, (size_t)ojlen, 1u) == 0) {
                    os_has_pending = 0u;
                    last_os_trace_seq = tr.seq;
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

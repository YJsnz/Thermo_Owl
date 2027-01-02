#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../../firmware/network/mqtt_v1_codec.h"
#include "../../firmware/network/net_provision_cfg.h"

int main(void) {
    /* 1. Provisioning form parsing & URL decode */
    owl_net_config_t cfg;
    const char *form = "ssid=My+Home+WiFi&pass=sec%40123&broker=10.223.136.177&port=1883&device=bearpi-01&user=bearpi-01&mpass=pw%21";
    assert(owl_net_parse_form_body(form, strlen(form), &cfg) == 0);
    assert(cfg.valid == 1);
    assert(strcmp(cfg.ssid, "My Home WiFi") == 0);
    assert(strcmp(cfg.password, "sec@123") == 0);
    assert(strcmp(cfg.broker_host, "10.223.136.177") == 0);
    assert(cfg.broker_port == 1883);
    assert(strcmp(cfg.device_id, "bearpi-01") == 0);
    assert(strcmp(cfg.mqtt_user, "bearpi-01") == 0);
    assert(strcmp(cfg.mqtt_pass, "pw!") == 0);

    /* Reject missing broker or invalid port */
    assert(owl_net_parse_form_body("ssid=OnlySsid", 13, &cfg) < 0);
    assert(owl_net_parse_form_body("ssid=A&broker=1.2.3.4&port=70000", 32, &cfg) < 0);

    /* Portal HTML rendering */
    char html[2048];
    int hlen = owl_net_render_portal_html(html, sizeof(html), &cfg);
    assert(hlen > 100);
    assert(strstr(html, "Thermo_Owl") != NULL);
    assert(strstr(html, "10.223.136.177") != NULL);

    /* 2. MQTT 3.1.1 wire packet encoding */
    uint8_t pkt[256];
    int clen = owl_mqtt_encode_connect(pkt, sizeof(pkt), "bearpi-01", "bearpi-01", "pw!", 30);
    assert(clen > 12);
    assert(pkt[0] == 0x10); /* CONNECT */

    char env_json[256];
    int elen = owl_mqtt_format_env_json(
        env_json, sizeof(env_json),
        "bearpi-01", "7d3a9c10", 42, 183420,
        "air_temperature", 2412, "centi_celsius", 0);
    assert(elen > 20);
    printf("ENV_JSON=%s\n", env_json);

    int plen = owl_mqtt_encode_publish(pkt, sizeof(pkt), "ts/v1/bearpi-01/env", env_json, (size_t)elen, 1, 7);
    assert(plen > elen + 4);
    assert(pkt[0] == 0x32); /* PUBLISH QoS 1 */

    assert(owl_mqtt_encode_pingreq(pkt, sizeof(pkt)) == 2);
    assert(pkt[0] == 0xC0 && pkt[1] == 0x00);

    char os_json[320];
    int olen = owl_mqtt_format_os_json(
        os_json, sizeof(os_json),
        "bearpi-01", "boot-20261230-01", 5, 123020,
        "sensor", 42, 123000, 123010, 123020, 123050, 10, 100, "ok");
    assert(olen > 20);
    printf("OS_JSON=%s\n", os_json);

    printf("network_codec_test: OK\n");
    return 0;
}

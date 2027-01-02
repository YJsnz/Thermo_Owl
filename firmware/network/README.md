# firmware/network

提供小熊派 Hi3861 **NTAG213 碰一碰 SoftAP 配网**与 **MQTT v1 局域网上行**纯 C 模块：

- `net_provision_cfg.{h,c}`：平台无关的 URL 解码、表单解析、`owl_net_config_t` 配置校验与移动端 HTML 配网页渲染（`http://192.168.4.1`）。
- `mqtt_v1_codec.{h,c}`：零依赖 MQTT 3.1.1 `CONNECT`/`PUBLISH`/`PINGREQ` 报文编码与 `contracts/v1` `env`/`os` JSON 格式化。
- `hi3861_wifi_mqtt.{h,c}`：Hi3861 OpenHarmony Wi-Fi SoftAP/STA、`utils_file` Flash 持久化与 LwIP BSD TCP 适配（主机编译自动回退为桩函数）。

详细配网与本机 Mosquitto 联调步骤见 [docs/nfc_softap_provisioning.md](../../docs/nfc_softap_provisioning.md)。

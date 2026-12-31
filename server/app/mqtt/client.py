"""Paho MQTT v2 adapter with automatic reconnect and QoS 1 delivery."""
from __future__ import annotations

import threading
import logging
from typing import Any

try:
    import paho.mqtt.client as mqtt
except ImportError:  # service can still run with MQTT disabled in local unit tests
    mqtt = None


class MqttUnavailable(ConnectionError):
    pass


class MqttClient:
    def __init__(self, settings, ingestor, client_obj=None):
        if mqtt is None and client_obj is None:
            raise RuntimeError("install server/requirements.txt to enable MQTT")
        self.settings = settings
        self.ingestor = ingestor
        self.connected = threading.Event()
        self.client = client_obj or mqtt.Client(mqtt.CallbackAPIVersion.VERSION2, client_id=settings.mqtt_client_id, protocol=mqtt.MQTTv311)
        if client_obj is None and settings.mqtt_username:
            self.client.username_pw_set(settings.mqtt_username, settings.mqtt_password)
        if client_obj is None and settings.mqtt_tls:
            self.client.tls_set()
        self.client.reconnect_delay_set(min_delay=1, max_delay=30)
        self.client.on_connect = self._on_connect
        self.client.on_disconnect = self._on_disconnect
        self.client.on_message = self._on_message

    def _on_connect(self, client, userdata, flags, reason_code, properties):
        if getattr(reason_code, "is_failure", False):
            self.connected.clear()
            return
        self.connected.set()
        for message_type in ("env", "point", "os", "ack"):
            client.subscribe(f"ts/v1/+/{message_type}", qos=1)

    def _on_disconnect(self, client, userdata, disconnect_flags, reason_code, properties):
        self.connected.clear()

    def _on_message(self, client, userdata, message):
        try:
            self.ingestor.handle(message.topic, message.payload)
        except Exception as exc:
            logging.getLogger(__name__).warning("Rejected MQTT message topic=%s error=%s", message.topic, exc)

    def start(self) -> None:
        self.client.connect_async(self.settings.mqtt_host, self.settings.mqtt_port, self.settings.mqtt_keepalive_s)
        self.client.loop_start()

    def publish(self, topic: str, payload: bytes, qos: int = 1) -> None:
        if not self.connected.is_set():
            raise MqttUnavailable("MQTT broker is offline")
        info = self.client.publish(topic, payload, qos=qos, retain=False)
        if info.rc != getattr(mqtt, "MQTT_ERR_SUCCESS", 0):
            raise MqttUnavailable(f"MQTT publish failed with rc={info.rc}")
        wait = getattr(info, "wait_for_publish", None)
        if wait:
            wait(timeout=5.0)
            published = getattr(info, "is_published", lambda: True)()
            if not published:
                raise MqttUnavailable("MQTT QoS publish acknowledgement timed out")

    def stop(self) -> None:
        try:
            self.client.disconnect()
        finally:
            self.client.loop_stop()
            self.connected.clear()

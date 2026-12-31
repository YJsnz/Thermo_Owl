"""Environment-backed service configuration."""
from __future__ import annotations

import os
from dataclasses import dataclass
from pathlib import Path


ROOT = Path(__file__).resolve().parents[2]


def _devices(value: str) -> frozenset[str]:
    return frozenset(part.strip() for part in value.split(",") if part.strip())


@dataclass(frozen=True)
class Settings:
    database_path: Path = ROOT / "data" / "telemetry.db"
    allowed_devices: frozenset[str] = frozenset()
    online_timeout_s: int = 45
    mqtt_host: str = ""
    mqtt_port: int = 1883
    mqtt_username: str = ""
    mqtt_password: str = ""
    mqtt_client_id: str = "thermo-owl-server"
    mqtt_keepalive_s: int = 30
    mqtt_enabled: bool = True
    mqtt_tls: bool = False
    command_ack_timeout_s: int = 10

    @classmethod
    def from_env(cls) -> "Settings":
        return cls(
            database_path=Path(os.getenv("THERMO_DB_PATH", str(ROOT / "data" / "telemetry.db"))),
            allowed_devices=_devices(os.getenv("THERMO_ALLOWED_DEVICES", "")),
            online_timeout_s=max(1, int(os.getenv("THERMO_ONLINE_TIMEOUT_S", "45"))),
            mqtt_host=os.getenv("THERMO_MQTT_HOST", "").strip(),
            mqtt_port=int(os.getenv("THERMO_MQTT_PORT", "1883")),
            mqtt_username=os.getenv("THERMO_MQTT_USERNAME", ""),
            mqtt_password=os.getenv("THERMO_MQTT_PASSWORD", ""),
            mqtt_client_id=os.getenv("THERMO_MQTT_CLIENT_ID", "thermo-owl-server"),
            mqtt_keepalive_s=max(5, int(os.getenv("THERMO_MQTT_KEEPALIVE_S", "30"))),
            mqtt_enabled=os.getenv("THERMO_MQTT_ENABLED", "1").lower() not in {"0", "false", "no"},
            mqtt_tls=os.getenv("THERMO_MQTT_TLS", "0").lower() in {"1", "true", "yes"},
            command_ack_timeout_s=max(1, int(os.getenv("THERMO_COMMAND_ACK_TIMEOUT_S", "10"))),
        )

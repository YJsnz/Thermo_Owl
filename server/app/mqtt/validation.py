"""Schema and semantic validation delegated to contracts/v1."""
from __future__ import annotations

import json
from pathlib import Path
from typing import Any

from jsonschema import Draft202012Validator

from contracts.v1.semantic import validate_ack_against_command, validate_message_semantics


class ProtocolError(ValueError):
    pass


class ContractValidator:
    def __init__(self, contracts_dir: Path | None = None, allowed_devices: frozenset[str] = frozenset()):
        self.contracts_dir = contracts_dir or Path(__file__).resolve().parents[3] / "contracts" / "v1"
        self.allowed_devices = allowed_devices
        self._validators: dict[str, Draft202012Validator] = {}
        for message_type in ("env", "point", "os", "cmd", "ack"):
            schema = json.loads((self.contracts_dir / f"{message_type}.schema.json").read_text(encoding="utf-8"))
            Draft202012Validator.check_schema(schema)
            self._validators[message_type] = Draft202012Validator(schema)

    @staticmethod
    def decode(payload: bytes | str) -> dict[str, Any]:
        def pairs(items):
            result = {}
            for key, value in items:
                if key in result:
                    raise ProtocolError(f"duplicate JSON key: {key}")
                result[key] = value
            return result

        try:
            text = payload.decode("utf-8", errors="strict") if isinstance(payload, bytes) else payload
            value = json.loads(text, object_pairs_hook=pairs, parse_constant=lambda x: (_ for _ in ()).throw(ProtocolError(f"non-finite number: {x}")))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            raise ProtocolError("payload must be UTF-8 JSON") from exc
        if not isinstance(value, dict):
            raise ProtocolError("payload must be a JSON object")
        return value

    def validate(self, message_type: str, device_from_topic: str, payload: bytes | str) -> dict[str, Any]:
        if message_type not in {"env", "point", "os", "ack"}:
            raise ProtocolError("only env, point, os and ack are accepted from devices")
        if not self.allowed_devices:
            raise ProtocolError("THERMO_ALLOWED_DEVICES must contain at least one authorized device")
        if device_from_topic not in self.allowed_devices:
            raise ProtocolError("device is not in THERMO_ALLOWED_DEVICES")
        value = self.decode(payload)
        errors = sorted(self._validators[message_type].iter_errors(value), key=lambda e: list(e.absolute_path))
        if errors:
            raise ProtocolError("; ".join(f"{'.'.join(map(str, e.absolute_path)) or '$'}: {e.message}" for e in errors[:5]))
        if value.get("device") != device_from_topic:
            raise ProtocolError("payload device must match MQTT topic device")
        semantic_errors = validate_message_semantics(value)
        if semantic_errors:
            raise ProtocolError("; ".join(semantic_errors))
        return value

    @staticmethod
    def validate_ack(message: dict[str, Any], command: dict[str, Any]) -> None:
        errors = validate_ack_against_command(command, message)
        if errors:
            raise ProtocolError("; ".join(errors))

    def validate_command(self, message: dict[str, Any]) -> None:
        errors = sorted(self._validators["cmd"].iter_errors(message), key=lambda e: list(e.absolute_path))
        if errors:
            raise ProtocolError("; ".join(f"{'.'.join(map(str, e.absolute_path)) or '$'}: {e.message}" for e in errors[:5]))

"""MQTT ingress: topic identity, contract checks, dedupe and cursor event fanout."""
from __future__ import annotations

from typing import Any, Callable

from .topics import parse_topic
from .validation import ContractValidator, ProtocolError
from ..storage.repository import TelemetryRepository


class MessageIngestor:
    def __init__(self, validator: ContractValidator, repository: TelemetryRepository, publish_event: Callable[[dict[str, Any]], None] | None = None):
        self.validator = validator
        self.repository = repository
        self.publish_event = publish_event or (lambda event: None)

    def handle(self, topic: str, payload: bytes | str) -> dict[str, Any] | None:
        device, message_type = parse_topic(topic)
        message = self.validator.validate(message_type, device, payload)
        if message_type == "ack":
            command = self.repository.get_command(device, message["boot_id"], message["cmd_id"])
            if not command:
                raise ProtocolError("ack does not reference a persisted command")
            self.validator.validate_ack(message, command["payload"])
        event = self.repository.store_message(message_type, message)
        if event is not None:
            self.publish_event(event)
        return event

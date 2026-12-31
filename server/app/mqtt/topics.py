"""MQTT v1 topic parsing and construction."""
from __future__ import annotations

import re

_TOPIC = re.compile(r"^ts/v1/([A-Za-z0-9][A-Za-z0-9_.-]{0,63})/(env|point|os|cmd|ack)$")


def parse_topic(topic: str) -> tuple[str, str]:
    match = _TOPIC.fullmatch(topic)
    if not match:
        raise ValueError("topic must match ts/v1/{device}/{env|point|os|cmd|ack}")
    return match.group(1), match.group(2)


def topic_for(device: str, message_type: str) -> str:
    value = f"ts/v1/{device}/{message_type}"
    parse_topic(value)
    return value

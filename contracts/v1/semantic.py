"""Cross-field semantic checks for Thermo_Owl v1 messages.

JSON Schema 2020-12 不能表达字段之间的数值比较、非有限数字的有限性检查 (在某些
Python 解码器下可出现 inf/NaN)，也不能按原命令动作核对 ack。消费端应先执行
JSON Schema 校验，再把通过 schema 的消息交给这里检查。

整数字段统一采用 JSON Schema 的 integer 语义：`124000`、`124000.0`、`1.24e5`
被视为同一个整数值并参与比较，不能因为数值写成小数或科学计数法而跳过校验。
"""

from __future__ import annotations

import math
from typing import Any

IDLE_STOP_REASON = "already_idle"


def _is_int(value: Any) -> bool:
    """按 JSON Schema 的 integer 语义判断：无小数部分的有限 ABI 数值，排除布尔值。"""
    if isinstance(value, bool):
        return False
    if isinstance(value, int):
        return True
    if isinstance(value, float):
        return math.isfinite(value) and value.is_integer()
    return False


def _is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool)


def validate_point_semantics(message: dict[str, Any]) -> list[str]:
    """检查 point 的有限坐标和采样/消息时标关系。"""
    if not isinstance(message, dict):
        return ["point: 必须为对象"]

    errors: list[str] = []
    for field in ("x_mm", "y_mm"):
        value = message.get(field)
        if not _is_number(value):
            errors.append(f"point.{field}: 必须为有限数值")
            continue
        try:
            finite = math.isfinite(float(value))
        except (OverflowError, ValueError):
            finite = False
        if not finite:
            errors.append(f"point.{field}: 必须为有限数值")

    sample_time = message.get("t_ms")
    message_time = message.get("t_mono_ms")
    if _is_int(sample_time) and _is_int(message_time) and sample_time > message_time:
        errors.append("point.t_ms: 采样时刻不得晚于消息产生时间 t_mono_ms")
    return errors


def validate_os_semantics(message: dict[str, Any]) -> list[str]:
    """检查已执行任务实例的时间顺序、等待时长和消息时标。"""
    if not isinstance(message, dict):
        return ["os: 必须为对象"]

    errors: list[str] = []
    release_ms = message.get("release_ms")
    start_ms = message.get("start_ms")
    finish_ms = message.get("finish_ms")
    wait_ms = message.get("wait_ms")
    message_time = message.get("t_mono_ms")
    if not all(_is_int(value) for value in (release_ms, start_ms, finish_ms, wait_ms, message_time)):
        return errors

    if not (release_ms <= start_ms <= finish_ms):
        errors.append("os: 必须满足 release_ms <= start_ms <= finish_ms")
    if wait_ms != start_ms - release_ms:
        errors.append("os.wait_ms: 必须等于 start_ms - release_ms")
    if finish_ms > message_time:
        errors.append("os.finish_ms: 不得晚于消息产生时间 t_mono_ms")
    return errors


def validate_ack_against_command(
    command: dict[str, Any],
    ack: dict[str, Any],
) -> list[str]:
    """按原命令检查 ack 关联和 start/stop 的扫描号、空闲停止语义。"""
    if not isinstance(command, dict) or not isinstance(ack, dict):
        return ["command/ack: 必须为对象"]

    errors: list[str] = []
    for field in ("cmd_id", "device", "boot_id", "kind"):
        if ack.get(field) != command.get(field):
            errors.append(f"ack.{field}: 必须与命令一致")

    action = command.get("action")
    state = ack.get("state")
    if action == "start" and state in ("running", "completed") and "scan_id" not in ack:
        errors.append("ack.scan_id: start 命令的 running/completed 回执必须提供 scan_id")
    if action == "stop" and state == "completed" and "scan_id" not in ack:
        if ack.get("reason") != IDLE_STOP_REASON:
            errors.append(f"ack.reason: stop 空闲成功回执必须使用 {IDLE_STOP_REASON}")
    return errors


def validate_message_semantics(message: dict[str, Any]) -> list[str]:
    """对不需要原命令上下文的消息进行语义校验。"""
    if not isinstance(message, dict):
        return ["message: 必须为对象"]
    schema = message.get("schema")
    if schema == "ts/v1/point":
        return validate_point_semantics(message)
    if schema == "ts/v1/os":
        return validate_os_semantics(message)
    return []

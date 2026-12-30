"""Validate point, os, cmd, and ack v1 messages against their JSON Schemas.

MQTT 主题与消息体 device 的一致性属于传输层检查，不在本脚本范围内。
命令信封按契约不携带 t_mono_ms；其余设备上行消息使用公共信封。
"""

from __future__ import annotations

import copy
import json
from pathlib import Path

from jsonschema import Draft202012Validator

ROOT = Path(__file__).resolve().parents[2]
CONTRACT_DIR = ROOT / "contracts" / "v1"
EXAMPLE_DIR = CONTRACT_DIR / "examples"

UINT32_MAX = 2**32 - 1
SAFE_INT_MAX = 2**53 - 1

SCHEMA_FILES = {
    "point": "point.schema.json",
    "os": "os.schema.json",
    "cmd": "cmd.schema.json",
    "ack": "ack.schema.json",
}

EXAMPLE_PATTERNS = {
    "point": "point_*.json",
    "os": "os_*.json",
    "cmd": "cmd_*.json",
    "ack": "ack_*.json",
}

BASE_EXAMPLES = {
    "point": "point_surface_temperature.json",
    "os": "os_task_trace.json",
    "cmd": "cmd_scan_start.json",
    "ack": "ack_accepted.json",
}


def load_json(path: Path) -> dict:
    with path.open(encoding="utf-8") as file:
        return json.load(file)


def message(base: dict, **overrides) -> dict:
    result = copy.deepcopy(base)
    result.update(overrides)
    return result


def expect_valid(validator: Draft202012Validator, name: str, value: dict) -> None:
    errors = list(validator.iter_errors(value))
    if errors:
        raise AssertionError(f"{name}: expected valid, got {errors[0].message}")


def expect_invalid(validator: Draft202012Validator, name: str, value: dict) -> None:
    if not list(validator.iter_errors(value)):
        raise AssertionError(f"{name}: expected invalid, but the message passed")


def main() -> int:
    schemas = {
        name: load_json(CONTRACT_DIR / filename)
        for name, filename in SCHEMA_FILES.items()
    }
    validators: dict[str, Draft202012Validator] = {}
    for name, schema in schemas.items():
        Draft202012Validator.check_schema(schema)
        validators[name] = Draft202012Validator(schema)

    checks = 0
    bases = {
        name: load_json(EXAMPLE_DIR / filename)
        for name, filename in BASE_EXAMPLES.items()
    }

    def valid(name: str, schema_name: str, value: dict) -> None:
        nonlocal checks
        expect_valid(validators[schema_name], name, value)
        checks += 1

    def invalid(name: str, schema_name: str, value: dict) -> None:
        nonlocal checks
        expect_invalid(validators[schema_name], name, value)
        checks += 1

    for schema_name, pattern in EXAMPLE_PATTERNS.items():
        paths = sorted(EXAMPLE_DIR.glob(pattern))
        if not paths:
            raise AssertionError(f"no {schema_name} examples found")
        for path in paths:
            valid(path.name, schema_name, load_json(path))

    for schema_name, base in bases.items():
        for field in schemas[schema_name]["required"]:
            value = copy.deepcopy(base)
            value.pop(field)
            invalid(f"{schema_name} missing {field}", schema_name, value)

        invalid(
            f"{schema_name} unknown field",
            schema_name,
            message(base, extra=1),
        )
        invalid(
            f"{schema_name} wrong schema",
            schema_name,
            message(base, schema="ts/v1/unknown"),
        )
        invalid(
            f"{schema_name} wrong kind",
            schema_name,
            message(base, kind="unknown"),
        )

    id_valid = (
        ("single char", "a"),
        ("digit first", "0device"),
        ("allowed punctuation", "bear_01.A-B"),
        ("max length 64", "a" * 64),
    )
    id_invalid = (
        ("empty", ""),
        ("length 65", "a" * 65),
        ("leading dot", ".device"),
        ("leading hyphen", "-device"),
        ("leading underscore", "_device"),
        ("trailing newline", "bearpi-01\n"),
        ("leading newline", "\nbearpi-01"),
        ("trailing space", "bearpi-01 "),
        ("embedded space", "bearpi 01"),
        ("tab", "bearpi\t01"),
        ("NUL", "bearpi\x00" + "01"),
        ("control char", "bearpi\u0001" + "01"),
        ("MQTT slash", "bearpi/01"),
        ("MQTT plus", "bearpi+01"),
        ("MQTT hash", "bearpi#01"),
    )
    for schema_name, base in bases.items():
        for field in ("device", "boot_id"):
            for label, value in id_valid:
                valid(
                    f"{schema_name} {field} {label}",
                    schema_name,
                    message(base, **{field: value}),
                )
            for label, value in id_invalid:
                invalid(
                    f"{schema_name} {field} {label}",
                    schema_name,
                    message(base, **{field: value}),
                )

        for value in (0, UINT32_MAX):
            valid(
                f"{schema_name} seq {value}",
                schema_name,
                message(base, seq=value),
            )
        for value in (-1, UINT32_MAX + 1):
            invalid(
                f"{schema_name} seq out of range {value}",
                schema_name,
                message(base, seq=value),
            )

    for schema_name in ("point", "os", "ack"):
        base = bases[schema_name]
        for value in (0, UINT32_MAX, UINT32_MAX + 1, SAFE_INT_MAX):
            valid(
                f"{schema_name} t_mono_ms {value}",
                schema_name,
                message(base, t_mono_ms=value),
            )
        for value in (-1, SAFE_INT_MAX + 1, 2**64 - 1):
            invalid(
                f"{schema_name} t_mono_ms out of range {value}",
                schema_name,
                message(base, t_mono_ms=value),
            )

    # cmd 是命令信封，不带 t_mono_ms。
    invalid(
        "cmd must not carry t_mono_ms",
        "cmd",
        message(bases["cmd"], t_mono_ms=0),
    )

    # ---------- point ----------
    point = bases["point"]
    for value in (1, UINT32_MAX):
        valid(f"point scan_id {value}", "point", message(point, scan_id=value))
    for value in (0, UINT32_MAX + 1):
        invalid(
            f"point scan_id out of range {value}",
            "point",
            message(point, scan_id=value),
        )

    for value in (0, UINT32_MAX):
        valid(f"point point_id {value}", "point", message(point, point_id=value))
    for value in (-1, UINT32_MAX + 1):
        invalid(
            f"point point_id out of range {value}",
            "point",
            message(point, point_id=value),
        )

    for value in (0, 1, 2):
        valid(f"point attempt {value}", "point", message(point, attempt=value))
    for value in (-1, 3):
        invalid(
            f"point attempt out of range {value}",
            "point",
            message(point, attempt=value),
        )

    for value in (1, UINT32_MAX):
        valid(f"point cal_id {value}", "point", message(point, cal_id=value))
    for value in (0, UINT32_MAX + 1):
        invalid(
            f"point cal_id out of range {value}",
            "point",
            message(point, cal_id=value),
        )

    for value in (-3000, -300.5, 0, 300.0, 3000):
        valid(f"point x_mm {value}", "point", message(point, x_mm=value))
    for value in (-3001, 3001, float("inf"), float("-inf")):
        invalid(
            f"point x_mm invalid {value}",
            "point",
            message(point, x_mm=value),
        )
    for value in (0.1, 1500.0, 6000.0):
        valid(f"point y_mm {value}", "point", message(point, y_mm=value))
    invalid("point x_mm string", "point", message(point, x_mm="300"))
    for value in (0, -1, 6001.0, float("inf")):
        invalid(
            f"point y_mm invalid {value}",
            "point",
            message(point, y_mm=value),
        )
    invalid("point y_mm string", "point", message(point, y_mm="500"))

    for value in (0, UINT32_MAX, UINT32_MAX + 1, SAFE_INT_MAX):
        valid(f"point t_ms {value}", "point", message(point, t_ms=value))
    for value in (-1, SAFE_INT_MAX + 1, 2**64 - 1):
        invalid(
            f"point t_ms out of range {value}",
            "point",
            message(point, t_ms=value),
        )

    for value in (-32768, 0, 2412, 32767):
        valid(
            f"point T_centi {value}",
            "point",
            message(point, T_centi=value),
        )
    for value in (-32769, 32768):
        invalid(
            f"point T_centi out of range {value}",
            "point",
            message(point, T_centi=value),
        )
    invalid("point T_centi float", "point", message(point, T_centi=24.12))
    invalid("point T_centi string", "point", message(point, T_centi="2412"))

    for flags in (0, 2):
        valid(
            f"point flags {flags} with reading",
            "point",
            message(point, flags=flags, T_centi=2412),
        )
    for flags in (1, 3):
        valid(
            f"point flags {flags} placeholder",
            "point",
            message(point, flags=flags, T_centi=0),
        )
        invalid(
            f"point flags {flags} nonzero",
            "point",
            message(point, flags=flags, T_centi=2412),
        )
    for flags in (-1, 4):
        invalid(
            f"point flags out of range {flags}",
            "point",
            message(point, flags=flags),
        )

    # ---------- os ----------
    os_message = bases["os"]
    for value in ("sensor", "field_publish", "SensorTask"):
        valid(f"os task {value}", "os", message(os_message, task=value))
    for value in ("", "1sensor", "sensor-task", "sensor task", "s" * 33):
        invalid(f"os task invalid {value!r}", "os", message(os_message, task=value))

    for value in (0, UINT32_MAX):
        valid(f"os instance {value}", "os", message(os_message, instance=value))
    for value in (-1, UINT32_MAX + 1):
        invalid(
            f"os instance out of range {value}",
            "os",
            message(os_message, instance=value),
        )

    for field in (
        "release_ms",
        "start_ms",
        "finish_ms",
        "due_ms",
        "wait_ms",
        "budget_ms",
    ):
        for value in (0, SAFE_INT_MAX):
            valid(f"os {field} {value}", "os", message(os_message, **{field: value}))
        for value in (-1, SAFE_INT_MAX + 1):
            invalid(
                f"os {field} out of range {value}",
                "os",
                message(os_message, **{field: value}),
            )

    for value in ("ok", "a" * 64):
        valid(
            f"os reason length {len(value)}",
            "os",
            message(os_message, reason=value),
        )
    for value in ("", "a" * 65):
        invalid(
            f"os reason invalid length {len(value)}",
            "os",
            message(os_message, reason=value),
        )
    invalid("os reason not string", "os", message(os_message, reason=1))

    # ---------- cmd ----------
    cmd_start = bases["cmd"]
    cmd_stop = load_json(EXAMPLE_DIR / "cmd_scan_stop.json")
    valid("cmd stop example", "cmd", cmd_stop)
    valid(
        "cmd stop ignores out-of-range cal_id",
        "cmd",
        message(cmd_stop, cal_id=0),
    )
    valid(
        "cmd stop ignores non-string roi_id",
        "cmd",
        message(cmd_stop, roi_id=123),
    )
    valid(
        "cmd stop ignores non-integer limit_ms",
        "cmd",
        message(cmd_stop, limit_ms="ignored"),
    )
    for field in ("cal_id", "roi_id", "limit_ms"):
        value = copy.deepcopy(cmd_start)
        value.pop(field)
        invalid(f"cmd start missing {field}", "cmd", value)

    for value in ("pause", "", None):
        invalid(
            f"cmd action invalid {value!r}",
            "cmd",
            message(cmd_start, action=value),
        )

    for value in (1, 600000):
        valid(f"cmd ttl_ms {value}", "cmd", message(cmd_start, ttl_ms=value))
    for value in (0, 600001):
        invalid(
            f"cmd ttl_ms out of range {value}",
            "cmd",
            message(cmd_start, ttl_ms=value),
        )

    for value in (1, 3600000):
        valid(f"cmd limit_ms {value}", "cmd", message(cmd_start, limit_ms=value))
    for value in (0, 3600001):
        invalid(
            f"cmd limit_ms out of range {value}",
            "cmd",
            message(cmd_start, limit_ms=value),
        )

    for value in (1, UINT32_MAX):
        valid(f"cmd cal_id {value}", "cmd", message(cmd_start, cal_id=value))
    for value in (0, UINT32_MAX + 1):
        invalid(
            f"cmd cal_id out of range {value}",
            "cmd",
            message(cmd_start, cal_id=value),
        )

    for field in ("cmd_id", "roi_id"):
        for label, value in id_valid:
            valid(
                f"cmd {field} {label}",
                "cmd",
                message(cmd_start, **{field: value}),
            )
        for label, value in id_invalid:
            invalid(
                f"cmd {field} {label}",
                "cmd",
                message(cmd_start, **{field: value}),
            )

    # ---------- ack ----------
    ack_accepted = bases["ack"]
    for value in ("unknown", "", None):
        invalid(
            f"ack state invalid {value!r}",
            "ack",
            message(ack_accepted, state=value),
        )

    failed = message(ack_accepted, state="failed")
    failed.pop("scan_id", None)
    invalid("ack failed without reason", "ack", failed)
    valid(
        "ack failed with reason and no scan",
        "ack",
        message(failed, reason="not_calibrated"),
    )

    canceled = message(ack_accepted, state="canceled", reason="user_stop")
    canceled.pop("scan_id", None)
    invalid("ack canceled without scan_id", "ack", canceled)
    canceled_without_reason = message(ack_accepted, state="canceled")
    invalid("ack canceled without reason", "ack", canceled_without_reason)
    valid(
        "ack canceled with reason and scan_id",
        "ack",
        message(canceled, scan_id=7),
    )

    running_without_scan = message(ack_accepted, state="running")
    running_without_scan.pop("scan_id")
    invalid("ack running without scan_id", "ack", running_without_scan)

    completed_without_scan = message(ack_accepted, state="completed")
    completed_without_scan.pop("scan_id")
    invalid("ack completed without scan_id or reason", "ack", completed_without_scan)
    completed_idle = message(ack_accepted, state="completed", reason="already_idle")
    completed_idle.pop("scan_id")
    valid("ack completed idle with reason and no scan_id", "ack", completed_idle)

    accepted_without_scan = copy.deepcopy(ack_accepted)
    accepted_without_scan.pop("scan_id")
    valid("ack accepted without scan_id", "ack", accepted_without_scan)

    for value in ("ok", "a" * 64):
        valid(
            f"ack reason length {len(value)}",
            "ack",
            message(ack_accepted, state="failed", reason=value),
        )
    for value in ("", "a" * 65):
        invalid(
            f"ack reason invalid length {len(value)}",
            "ack",
            message(ack_accepted, state="failed", reason=value),
        )

    for value in (1, UINT32_MAX):
        valid(
            f"ack scan_id {value}",
            "ack",
            message(ack_accepted, state="running", scan_id=value),
        )
    for value in (0, UINT32_MAX + 1):
        invalid(
            f"ack scan_id out of range {value}",
            "ack",
            message(ack_accepted, state="running", scan_id=value),
        )

    for value in (0, UINT32_MAX):
        valid(
            f"ack last_point {value}",
            "ack",
            message(ack_accepted, last_point=value),
        )
    for value in (-1, UINT32_MAX + 1):
        invalid(
            f"ack last_point out of range {value}",
            "ack",
            message(ack_accepted, last_point=value),
        )

    for label, value in id_valid:
        valid(
            f"ack cmd_id {label}",
            "ack",
            message(ack_accepted, cmd_id=value),
        )
    for label, value in id_invalid:
        invalid(
            f"ack cmd_id {label}",
            "ack",
            message(ack_accepted, cmd_id=value),
        )

    print(f"contracts v1 messages: OK ({checks} cases)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

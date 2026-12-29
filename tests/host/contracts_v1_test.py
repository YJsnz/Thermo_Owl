"""Validate Thermo_Owl v1 env messages against their JSON Schema.

MQTT 主题与消息体 device 的一致性属于传输层检查，不在本 schema 测试范围内；
该检查列入 tests/integration/README.md 的后续接入验证。
"""

from __future__ import annotations

import copy
import json
from pathlib import Path

from jsonschema import Draft202012Validator

ROOT = Path(__file__).resolve().parents[2]
SCHEMA_PATH = ROOT / "contracts" / "v1" / "env.schema.json"
EXAMPLE_DIR = ROOT / "contracts" / "v1" / "examples"

UINT32_MAX = 2**32 - 1
SAFE_INT_MAX = 2**53 - 1


def load_json(path: Path) -> dict:
    with path.open(encoding="utf-8") as file:
        return json.load(file)


def expect_valid(validator: Draft202012Validator, name: str, message: dict) -> None:
    errors = list(validator.iter_errors(message))
    if errors:
        raise AssertionError(f"{name}: expected valid, got {errors[0].message}")


def expect_invalid(validator: Draft202012Validator, name: str, message: dict) -> None:
    if not list(validator.iter_errors(message)):
        raise AssertionError(f"{name}: expected invalid, but the message passed")


def main() -> int:
    schema = load_json(SCHEMA_PATH)
    Draft202012Validator.check_schema(schema)
    validator = Draft202012Validator(schema)
    checks = 0

    example_files = sorted(EXAMPLE_DIR.glob("env_*.json"))
    if not example_files:
        raise AssertionError("no env examples found")
    for path in example_files:
        expect_valid(validator, path.name, load_json(path))
        checks += 1

    base = load_json(EXAMPLE_DIR / "env_air_temperature.json")

    def message(**overrides) -> dict:
        result = copy.deepcopy(base)
        result.update(overrides)
        return result

    def valid(name: str, **overrides) -> None:
        nonlocal checks
        expect_valid(validator, name, message(**overrides))
        checks += 1

    def invalid(name: str, msg: dict) -> None:
        nonlocal checks
        expect_invalid(validator, name, msg)
        checks += 1

    def invalid_update(name: str, **overrides) -> None:
        invalid(name, message(**overrides))

    for field in schema["required"]:
        msg = copy.deepcopy(base)
        msg.pop(field)
        invalid(f"missing {field}", msg)

    valid_ids = (
        ("single char", "a"),
        ("digit first", "0device"),
        ("allowed punctuation", "bear_01.A-B"),
        ("max length 64", "a" * 64),
    )
    invalid_ids = (
        ("empty", ""),
        ("length 65", "a" * 65),
        ("leading dot", ".device"),
        ("leading hyphen", "-device"),
        ("leading underscore", "_device"),
        ("trailing newline", "bearpi-01\n"),
        ("leading newline", "\nbearpi-01"),
        ("trailing space", "bearpi-01 "),
        ("leading space", " bearpi-01"),
        ("embedded space", "bearpi 01"),
        ("tab", "bearpi\t01"),
        ("NUL", "bearpi\x00" + "01"),
        ("control char", "bearpi\u0001" + "01"),
        ("MQTT slash", "bearpi/01"),
        ("MQTT plus", "bearpi+01"),
        ("MQTT hash", "bearpi#01"),
    )
    for field in ("device", "boot_id"):
        for label, value in valid_ids:
            valid(f"{field} {label}", **{field: value})
        for label, value in invalid_ids:
            invalid_update(f"{field} {label}", **{field: value})

    for value in (-4000, -500, 0, 2412, 12500):
        valid(f"air_temperature {value}", value=value)
    for value in (-4001, 12501, 2**100):
        invalid_update(f"air_temperature out of range {value}", value=value)

    for value in (0, 54, 100):
        valid(f"humidity {value}", kind="humidity", unit="percent_rh", value=value)
    for value in (-1, 101):
        invalid_update(
            f"humidity out of range {value}",
            kind="humidity",
            unit="percent_rh",
            value=value,
        )

    for value in (0, 320, 65535):
        valid(
            f"illuminance {value}",
            kind="illuminance",
            unit="lux",
            value=value,
        )
    for value in (-1, 65536):
        invalid_update(
            f"illuminance out of range {value}",
            kind="illuminance",
            unit="lux",
            value=value,
        )

    for value in (0, UINT32_MAX):
        valid(f"seq {value}", seq=value)
    for value in (-1, UINT32_MAX + 1):
        invalid_update(f"seq out of range {value}", seq=value)
    for value in (0, UINT32_MAX, UINT32_MAX + 1, SAFE_INT_MAX):
        valid(f"t_mono_ms {value}", t_mono_ms=value)
    for value in (-1, SAFE_INT_MAX + 1, 2**64 - 1):
        invalid_update(f"t_mono_ms out of range {value}", t_mono_ms=value)

    kinds = (
        ("air_temperature", "centi_celsius", 2412),
        ("humidity", "percent_rh", 54),
        ("illuminance", "lux", 320),
    )
    for kind, unit, value in kinds:
        for flags in (0, 2):
            valid(
                f"{kind} flags {flags}",
                kind=kind,
                unit=unit,
                value=value,
                flags=flags,
            )
        for flags in (1, 3):
            valid(
                f"{kind} flags {flags} placeholder",
                kind=kind,
                unit=unit,
                value=0,
                flags=flags,
            )
            invalid_update(
                f"{kind} flags {flags} nonzero",
                kind=kind,
                unit=unit,
                value=value,
                flags=flags,
            )

    invalid_update(
        "humidity INVALID raw -1 must use placeholder 0",
        kind="humidity",
        unit="percent_rh",
        value=-1,
        flags=1,
    )
    invalid_update(
        "illuminance INVALID raw -1 must use placeholder 0",
        kind="illuminance",
        unit="lux",
        value=-1,
        flags=1,
    )

    invalid_update("unknown kind", kind="pressure")
    invalid_update("unit does not match kind", unit="lux")
    invalid_update("kind and unit both swapped", kind="humidity", unit="centi_celsius")
    invalid_update("wrong schema", schema="ts/v2/env")
    invalid_update("float value", value=24.12)
    invalid_update("string value", value="2412")
    invalid_update("null value", value=None)
    invalid_update("boolean value", value=True)
    invalid_update("seq float", seq=1.5)
    invalid_update("t_mono_ms float", t_mono_ms=1.5)
    invalid_update("flags above 3", flags=4)
    invalid_update("flags below 0", flags=-1)
    invalid_update("device not string", device=123)
    invalid_update("boot_id not string", boot_id=None)
    msg = copy.deepcopy(base)
    msg["extra"] = 1
    invalid("unknown field", msg)

    print(f"contracts v1 env: OK ({checks} cases)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

"""Validate Thermo_Owl v1 env messages against their JSON Schema."""

from __future__ import annotations

import copy
import json
from pathlib import Path

from jsonschema import Draft202012Validator

ROOT = Path(__file__).resolve().parents[2]
SCHEMA_PATH = ROOT / "contracts" / "v1" / "env.schema.json"
EXAMPLE_DIR = ROOT / "contracts" / "v1" / "examples"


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

    for filename in (
        "env_air_temperature.json",
        "env_zero_celsius.json",
        "env_invalid.json",
        "env_humidity.json",
        "env_illuminance.json",
    ):
        expect_valid(validator, filename, load_json(EXAMPLE_DIR / filename))
        checks += 1

    base = load_json(EXAMPLE_DIR / "env_air_temperature.json")

    for flags in (0, 1, 2, 3):
        message = copy.deepcopy(base)
        message["flags"] = flags
        expect_valid(validator, f"quality flags {flags}", message)
        checks += 1

    for value in (0, 100):
        message = copy.deepcopy(base)
        message.update(kind="humidity", unit="percent_rh", value=value)
        expect_valid(validator, f"humidity {value}", message)
        checks += 1

    for value in (0, 320):
        message = copy.deepcopy(base)
        message.update(kind="illuminance", unit="lux", value=value)
        expect_valid(validator, f"illuminance {value}", message)
        checks += 1

    cases = {
        "missing value": lambda message: message.pop("value"),
        "missing flags": lambda message: message.pop("flags"),
        "unknown field": lambda message: message.__setitem__("extra", 1),
        "wrong schema": lambda message: message.__setitem__("schema", "ts/v2/env"),
        "unknown kind": lambda message: message.__setitem__("kind", "pressure"),
        "unit does not match kind": lambda message: message.__setitem__("unit", "lux"),
        "kind and unit both swapped": lambda message: message.update(
            kind="humidity", unit="centi_celsius"
        ),
        "float temperature": lambda message: message.__setitem__("value", 24.12),
        "negative seq": lambda message: message.__setitem__("seq", -1),
        "seq too large": lambda message: message.__setitem__("seq", 4294967296),
        "negative time": lambda message: message.__setitem__("t_mono_ms", -1),
        "flags too large": lambda message: message.__setitem__("flags", 4),
        "flags negative": lambda message: message.__setitem__("flags", -1),
        "humidity above 100": lambda message: message.update(
            kind="humidity", unit="percent_rh", value=101
        ),
        "humidity below 0": lambda message: message.update(
            kind="humidity", unit="percent_rh", value=-1
        ),
        "negative illuminance": lambda message: message.update(
            kind="illuminance", unit="lux", value=-1
        ),
        "device contains slash": lambda message: message.__setitem__(
            "device", "bear/pi"
        ),
        "empty device": lambda message: message.__setitem__("device", ""),
    }

    for name, mutate in cases.items():
        message = copy.deepcopy(base)
        mutate(message)
        expect_invalid(validator, name, message)
        checks += 1

    print(f"contracts v1 env: OK ({checks} cases)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

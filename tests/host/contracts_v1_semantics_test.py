"""Validate cross-field semantics not expressible in JSON Schema."""

from __future__ import annotations

import copy
import json
import sys
from pathlib import Path

from jsonschema import Draft202012Validator

ROOT = Path(__file__).resolve().parents[2]
if str(ROOT) not in sys.path:
    sys.path.insert(0, str(ROOT))

from contracts.v1.semantic import (  # noqa: E402
    validate_ack_against_command,
    validate_message_semantics,
    validate_os_semantics,
    validate_point_semantics,
)

CONTRACT_DIR = ROOT / "contracts" / "v1"
EXAMPLE_DIR = CONTRACT_DIR / "examples"


def load_json(name: str) -> dict:
    with (EXAMPLE_DIR / name).open(encoding="utf-8") as file:
        return json.load(file)


def message(base: dict, **overrides) -> dict:
    result = copy.deepcopy(base)
    result.update(overrides)
    return result


def main() -> int:
    checks = 0

    def clean(name: str, errors: list[str]) -> None:
        nonlocal checks
        if errors:
            raise AssertionError(f"{name}: expected no semantic errors, got {errors}")
        checks += 1

    def has_error(name: str, errors: list[str], substring: str) -> None:
        nonlocal checks
        if not any(substring in error for error in errors):
            raise AssertionError(
                f"{name}: expected error containing {substring!r}, got {errors}"
            )
        checks += 1

    schemas = {
        "point": Draft202012Validator(
            json.loads((CONTRACT_DIR / "point.schema.json").read_text(encoding="utf-8"))
        ),
        "os": Draft202012Validator(
            json.loads((CONTRACT_DIR / "os.schema.json").read_text(encoding="utf-8"))
        ),
    }

    def schema_accepts(schema_name: str, value: dict) -> None:
        if not schemas[schema_name].is_valid(value):
            raise AssertionError(
                f"{schema_name}: regression case should pass JSON Schema before semantic validation"
            )

    for path in sorted(EXAMPLE_DIR.glob("point_*.json")):
        point = load_json(path.name)
        clean(path.name, validate_point_semantics(point))
        clean(f"{path.name} dispatch", validate_message_semantics(point))

    for path in sorted(EXAMPLE_DIR.glob("os_*.json")):
        trace = load_json(path.name)
        clean(path.name, validate_os_semantics(trace))
        clean(f"{path.name} dispatch", validate_message_semantics(trace))

    point = load_json("point_surface_temperature.json")
    has_error(
        "point sample after message",
        validate_point_semantics(message(point, t_ms=124000, t_mono_ms=123400)),
        "t_ms",
    )
    clean(
        "point sample equals message time",
        validate_point_semantics(message(point, t_ms=123400, t_mono_ms=123400)),
    )
    for value in (float("inf"), float("-inf"), float("nan")):
        has_error(
            f"point x_mm finite check {value}",
            validate_point_semantics(message(point, x_mm=value)),
            "x_mm",
        )
    has_error(
        "point y_mm nan",
        validate_point_semantics(message(point, y_mm=float("nan"))),
        "y_mm",
    )

    for sample_value in (124000, 124000.0, 1.24e5):
        for message_value in (123400, 123400.0, 1.234e5):
            candidate = message(
                point,
                t_ms=sample_value,
                t_mono_ms=message_value,
            )
            schema_accepts("point", candidate)
            has_error(
                f"point t_ms encoding {sample_value!r} vs {message_value!r}",
                validate_point_semantics(candidate),
                "t_ms",
            )
    for sample_value in (123390, 123390.0, 1.2339e5):
        for message_value in (123400, 123400.0, 1.234e5):
            candidate = message(
                point,
                t_ms=sample_value,
                t_mono_ms=message_value,
            )
            schema_accepts("point", candidate)
            clean(
                f"point t_ms valid encoding {sample_value!r} vs {message_value!r}",
                validate_point_semantics(candidate),
            )

    trace = load_json("os_task_trace.json")
    has_error(
        "os start before release",
        validate_os_semantics(message(trace, start_ms=122990)),
        "release_ms",
    )
    has_error(
        "os finish before start",
        validate_os_semantics(message(trace, finish_ms=123000)),
        "release_ms",
    )
    has_error(
        "os wait mismatch",
        validate_os_semantics(message(trace, wait_ms=999)),
        "wait_ms",
    )
    has_error(
        "os finish after message",
        validate_os_semantics(message(trace, finish_ms=123040, t_mono_ms=123020)),
        "finish_ms",
    )

    for start_value in (123020, 123020.0, 1.2302e5):
        candidate = message(trace, start_ms=start_value, finish_ms=123010)
        schema_accepts("os", candidate)
        has_error(
            f"os start encoding {start_value!r} after finish",
            validate_os_semantics(candidate),
            "release_ms",
        )
    for finish_value in (123010, 123010.0, 1.2301e5):
        candidate = message(trace, start_ms=123020, finish_ms=finish_value)
        schema_accepts("os", candidate)
        has_error(
            f"os finish encoding {finish_value!r} before start",
            validate_os_semantics(candidate),
            "release_ms",
        )
    for message_value in (123020, 123020.0, 1.2302e5):
        candidate = message(trace, finish_ms=123040, t_mono_ms=message_value)
        schema_accepts("os", candidate)
        has_error(
            f"os message time encoding {message_value!r} before finish",
            validate_os_semantics(candidate),
            "finish_ms",
        )
    for wait_value in (999, 999.0, 9.99e2):
        candidate = message(trace, wait_ms=wait_value)
        schema_accepts("os", candidate)
        has_error(
            f"os wait encoding {wait_value!r}",
            validate_os_semantics(candidate),
            "wait_ms",
        )
    for wait_value in (10, 10.0, 1.0e1):
        candidate = message(
            trace,
            release_ms=123000.0,
            start_ms=123010.0,
            finish_ms=123020.0,
            wait_ms=wait_value,
            t_mono_ms=123020.0,
        )
        schema_accepts("os", candidate)
        clean(
            f"os valid integral-float encodings wait {wait_value!r}",
            validate_os_semantics(candidate),
        )

    command_start = load_json("cmd_scan_start.json")
    command_stop = load_json("cmd_scan_stop.json")
    ack_accepted = load_json("ack_accepted.json")
    ack_completed = load_json("ack_completed.json")
    ack_canceled = load_json("ack_canceled.json")
    ack_idle = load_json("ack_stop_completed_idle.json")

    clean("start accepted", validate_ack_against_command(command_start, ack_accepted))
    clean("start completed", validate_ack_against_command(command_start, ack_completed))
    clean("stop canceled", validate_ack_against_command(command_stop, ack_canceled))
    clean("stop idle completed", validate_ack_against_command(command_stop, ack_idle))

    start_completed_no_scan = message(ack_accepted, state="completed", reason="done")
    start_completed_no_scan.pop("scan_id")
    has_error(
        "start completed without scan_id",
        validate_ack_against_command(command_start, start_completed_no_scan),
        "scan_id",
    )
    has_error(
        "stop idle with non-standard reason",
        validate_ack_against_command(
            command_stop,
            message(ack_idle, reason="other"),
        ),
        "already_idle",
    )
    has_error(
        "ack cmd_id mismatch",
        validate_ack_against_command(
            command_start,
            message(ack_idle, cmd_id="cmd-other"),
        ),
        "cmd_id",
    )
    accepted_without_scan = copy.deepcopy(ack_accepted)
    accepted_without_scan.pop("scan_id")
    clean(
        "start accepted without scan_id",
        validate_ack_against_command(command_start, accepted_without_scan),
    )

    print(f"contracts v1 semantics: OK ({checks} cases)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())

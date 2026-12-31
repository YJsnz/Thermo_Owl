"""Validate contracts/v1/calibration.schema.json and its bench example."""
import copy
import json
from pathlib import Path

from jsonschema import Draft202012Validator

ROOT = Path(__file__).resolve().parents[2]
SCHEMA_PATH = ROOT / "contracts" / "v1" / "calibration.schema.json"
EXAMPLE_PATH = ROOT / "contracts" / "v1" / "examples" / "calibration_bench_v1.json"


def _check_axis(axis: dict, name: str) -> None:
    req = {
        "center_us",
        "min_us",
        "max_us",
        "min_cdeg",
        "max_cdeg",
        "us_per_100deg",
        "direction",
        "backlash_cdeg",
    }
    assert set(axis.keys()) == req, f"{name} keys mismatch"
    assert 500 <= axis["min_us"] < axis["center_us"] < axis["max_us"] <= 2500
    assert axis["min_cdeg"] < axis["max_cdeg"]
    assert axis["direction"] in (-1, 1)
    assert 200 <= axis["us_per_100deg"] <= 2500
    assert 0 <= axis["backlash_cdeg"] <= 2000


def main() -> None:
    schema = json.loads(SCHEMA_PATH.read_text(encoding="utf-8"))
    example = json.loads(EXAMPLE_PATH.read_text(encoding="utf-8"))

    assert schema["$schema"] == "https://json-schema.org/draft/2020-12/schema"
    Draft202012Validator.check_schema(schema)
    validator = Draft202012Validator(schema)
    errors = list(validator.iter_errors(example))
    if errors:
        raise AssertionError(f"calibration example failed schema: {errors[0].message}")

    for field in schema["required"]:
        assert field in example, f"missing required field: {field}"

    assert example["schema_version"] == "1.0"
    assert isinstance(example["cal_id"], int) and 1 <= example["cal_id"] <= 4294967295
    assert example["clearance_verified"] is True
    _check_axis(example["pan"], "pan")
    _check_axis(example["tilt"], "tilt")

    geom = example["geometry"]
    assert geom["height_mm"] >= 100
    assert geom["y_far_mm"] > geom["y_near_mm"] > 0
    assert geom["x_half_mm"] > 0

    assert len(example["control_points"]) >= 4
    assert len(example["validation_points"]) >= 2
    assert example["validation_rmse_mm"] >= 0
    assert example["validation_max_err_mm"] >= example["validation_rmse_mm"] - 5.0
    assert example["validation_passed"] is True

    for value in (0, 4294967296):
        bad = copy.deepcopy(example)
        bad["cal_id"] = value
        if not list(validator.iter_errors(bad)):
            raise AssertionError(f"calibration schema accepted cal_id {value}")

    print("Calibration contract v1: OK")


if __name__ == "__main__":
    main()

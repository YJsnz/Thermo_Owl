"""Filesystem-backed immutable experiment result reader."""
from __future__ import annotations

import csv
from pathlib import Path

from .metrics import metrics_from_rows


class ExperimentService:
    def __init__(self, results_dir: Path):
        self.results_dir = Path(results_dir).resolve()

    def list_results(self) -> list[dict]:
        items = []
        for path in sorted(self.results_dir.glob("*.csv")):
            if path.name.endswith(".metrics.csv"):
                continue
            items.append(self.get_result(path.name))
        return items

    def get_result(self, name: str) -> dict:
        if Path(name).name != name or not name.endswith(".csv") or name.endswith(".metrics.csv"):
            raise ValueError("invalid experiment result name")
        path = (self.results_dir / name).resolve()
        if path.parent != self.results_dir or not path.is_file():
            raise FileNotFoundError(name)
        with path.open(encoding="utf-8", newline="") as f:
            rows = list(csv.DictReader(f))
        duration, switches = 60000, None
        meta = path.with_suffix(path.suffix + ".metrics.csv")
        if meta.exists():
            with meta.open(encoding="utf-8", newline="") as f:
                sidecar = next(csv.DictReader(f), None)
            if sidecar:
                duration = int(sidecar["duration_ms"])
                switches = int(sidecar["context_switches"])
        return {"name": name, "metrics": metrics_from_rows(rows, duration, switches)}

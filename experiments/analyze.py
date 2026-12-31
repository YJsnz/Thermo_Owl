"""Aggregate event CSVs emitted by sim_main into a compact metrics table."""
import argparse
import csv
from pathlib import Path
from server.app.experiments.metrics import metrics_from_rows


def metrics(path: Path):
    with path.open(encoding="utf-8", newline="") as stream:
        rows = list(csv.DictReader(stream))
    duration = 60000  # fallback for manually supplied S2 event files
    context_switches = None
    meta = path.with_suffix(path.suffix + ".metrics.csv")
    if meta.exists():
        with meta.open(encoding="utf-8", newline="") as f:
            mrow = next(csv.DictReader(f), None)
        if mrow:
            duration = int(mrow["duration_ms"])
            context_switches = int(mrow["context_switches"])
    return metrics_from_rows(rows, duration, context_switches)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("paths", nargs="*", type=Path, default=[Path("experiments/results")])
    args = ap.parse_args()
    paths = []
    for p in args.paths:
        paths.extend(sorted(x for x in p.glob("*.csv") if not x.name.endswith(".metrics.csv")) if p.is_dir() else [p])
    print("file,jobs,finalized_jobs,censored_jobs,miss_rate,avg_response_ms,max_response_ms,avg_wait_ms,overrun_rate,context_switches,cpu_utilization,high_miss_rate")
    for p in paths:
        m = metrics(p)
        print(f"{p.name},{m['jobs']},{m['finalized_jobs']},{m['censored_jobs']},{m['miss_rate']:.6f},{m['avg_response_ms']:.3f},{m['max_response_ms']},{m['avg_wait_ms']:.3f},{m['overrun_rate']:.6f},{m['context_switches']},{m['cpu_utilization']:.6f},{m['high_miss_rate']:.6f}")


if __name__ == "__main__":
    main()

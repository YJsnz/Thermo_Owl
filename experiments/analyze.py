"""Aggregate event CSVs emitted by sim_main into a compact metrics table."""
import argparse
import csv
from pathlib import Path


def metrics(path: Path):
    rows = list(csv.DictReader(path.open(encoding="utf-8", newline="")))
    jobs = rows
    completed = [r for r in rows if r["finish_ms"] != "0" and r["missed"] == "0"]
    miss_ids = [r for r in rows if r["missed"] == "1"]
    overrun_ids = [r for r in rows if r["overrun"] == "1"]
    response = [int(r["response_ms"]) for r in completed]
    waits = [int(r["wait_ms"]) for r in completed]
    run_ms = sum(int(r["exec_ms"]) for r in rows)
    duration = 60000  # fallback for manually supplied S2 event files
    context_switches = sum(r["start_ms"] != "0" for r in rows)
    meta = path.with_suffix(path.suffix + ".metrics.csv")
    if meta.exists():
        with meta.open(encoding="utf-8", newline="") as f:
            mrow = next(csv.DictReader(f), None)
        if mrow:
            duration = int(mrow["duration_ms"])
            context_switches = int(mrow["context_switches"])
    high_ids = [r for r in jobs if r["task_id"] in {"1", "2", "8"}]
    high_miss = sum(r["missed"] == "1" for r in high_ids)
    return {
        "jobs": len(jobs), "misses": len(miss_ids), "miss_rate": len(miss_ids) / len(jobs) if jobs else 0,
        "avg_response_ms": sum(response) / len(response) if response else 0,
        "max_response_ms": max(response, default=0), "avg_wait_ms": sum(waits) / len(waits) if waits else 0,
        "overrun_rate": len(overrun_ids) / len(jobs) if jobs else 0, "context_switches": context_switches,
        "cpu_utilization": run_ms / duration if duration else 0,
        "high_miss_rate": high_miss / len(high_ids) if high_ids else 0,
    }


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("paths", nargs="*", type=Path, default=[Path("experiments/results")])
    args = ap.parse_args()
    paths = []
    for p in args.paths:
        paths.extend(sorted(x for x in p.glob("*.csv") if not x.name.endswith(".metrics.csv")) if p.is_dir() else [p])
    print("file,jobs,miss_rate,avg_response_ms,max_response_ms,avg_wait_ms,overrun_rate,context_switches,cpu_utilization,high_miss_rate")
    for p in paths:
        m = metrics(p)
        print(f"{p.name},{m['jobs']},{m['miss_rate']:.6f},{m['avg_response_ms']:.3f},{m['max_response_ms']},{m['avg_wait_ms']:.3f},{m['overrun_rate']:.6f},{m['context_switches']},{m['cpu_utilization']:.6f},{m['high_miss_rate']:.6f}")


if __name__ == "__main__":
    main()

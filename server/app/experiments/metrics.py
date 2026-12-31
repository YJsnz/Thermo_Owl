"""Canonical ADS CSV metrics shared by CLI and service APIs."""
from __future__ import annotations


def metrics_from_rows(rows: list[dict[str, str]], duration: int = 60000, context_switches: int | None = None) -> dict:
    censored = [r for r in rows if r.get("censored", "0") == "1" or r.get("status") == "censored"]
    finalized = [r for r in rows if r not in censored]
    completed = [r for r in finalized if r.get("status") == "complete" or (r.get("status") is None and r.get("finish_ms", "0") != "0" and r.get("missed") == "0")]
    misses = [r for r in finalized if r.get("missed") == "1"]
    overruns = [r for r in finalized if r.get("overrun") == "1"]
    if context_switches is None:
        context_switches = sum(r.get("started") == "1" if "started" in r else r.get("start_ms") != "0" for r in rows)
    response = [int(r["response_ms"]) for r in completed]
    waits = [int(r["wait_ms"]) for r in completed]
    high = [r for r in finalized if r.get("task_id") in {"1", "2", "8"}]
    run_ms = sum(int(r.get("exec_ms", "0")) for r in rows)
    return {
        "jobs": len(rows), "finalized_jobs": len(finalized), "censored_jobs": len(censored),
        "misses": len(misses), "miss_rate": len(misses) / len(rows) if rows else 0.0,
        "settled_miss_rate": len(misses) / len(finalized) if finalized else 0.0,
        "avg_response_ms": sum(response) / len(response) if response else 0.0,
        "max_response_ms": max(response, default=0), "avg_wait_ms": sum(waits) / len(waits) if waits else 0.0,
        "overrun_rate": len(overruns) / len(rows) if rows else 0.0,
        "context_switches": context_switches, "cpu_utilization": run_ms / duration if duration else 0.0,
        "high_miss_rate": sum(r.get("missed") == "1" for r in high) / sum(r.get("task_id") in {"1", "2", "8"} for r in rows) if any(r.get("task_id") in {"1", "2", "8"} for r in rows) else 0.0,
    }

"""Read-only, ordered replay over persisted v1 message events."""
from __future__ import annotations


def replay_events(repository, device: str, boot_id: str | None = None, after_id: int = 0,
                  from_mono_ms: int | None = None, through_mono_ms: int | None = None,
                  limit: int = 500) -> dict:
    if from_mono_ms is not None and through_mono_ms is not None and from_mono_ms > through_mono_ms:
        raise ValueError("from_mono_ms must not be later than through_mono_ms")
    items = repository.events_after(after_id, limit, device, boot_id, from_mono_ms, through_mono_ms)
    rows = items
    return {"items": items, "next_cursor": rows[-1]["event_id"] if rows else after_id,
            "device": device, "boot_id": boot_id}

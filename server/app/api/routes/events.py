from fastapi import APIRouter, Query, Request

router = APIRouter()


@router.get("/events")
def events(request: Request, after_id: int = Query(default=0, ge=0), limit: int = Query(default=500, ge=1, le=2000), device: str | None = Query(default=None, min_length=1, max_length=64)):
    rows = request.app.state.repository.events_after(after_id, limit, device)
    return {"items": rows, "next_cursor": rows[-1]["event_id"] if rows else after_id}


@router.get("/devices")
def devices(request: Request):
    from datetime import datetime, timezone
    now = datetime.now(timezone.utc)
    timeout = request.app.state.settings.online_timeout_s
    items = request.app.state.repository.devices()
    for item in items:
        last = datetime.fromisoformat(item["last_seen_utc"])
        item["online"] = (now - last).total_seconds() <= timeout
    return {"items": items, "online_timeout_s": timeout}

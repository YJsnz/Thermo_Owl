from fastapi import APIRouter, HTTPException, Query, Request

router = APIRouter()


@router.get("/env")
def environment(request: Request, device: str = Query(min_length=1, max_length=64), after_id: int = Query(default=0, ge=0), limit: int = Query(default=500, ge=1, le=2000), start_utc: str | None = None, end_utc: str | None = None):
    if start_utc and end_utc and start_utc > end_utc:
        raise HTTPException(422, "start_utc must not be later than end_utc")
    rows = request.app.state.repository.samples("env_samples", device, after_id, limit, start_utc, end_utc)
    return {"items": rows, "next_cursor": rows[-1]["id"] if rows else after_id}

from fastapi import APIRouter, HTTPException, Query, Request

router = APIRouter()


@router.get("/points")
def points(request: Request, device: str = Query(min_length=1, max_length=64), scan_id: int | None = Query(default=None, ge=1, le=4294967295), after_id: int = Query(default=0, ge=0), limit: int = Query(default=500, ge=1, le=2000)):
    rows = request.app.state.repository.samples("point_samples", device, after_id, limit, scan_id=scan_id)
    return {"items": rows, "next_cursor": rows[-1]["id"] if rows else after_id}


@router.get("/scans")
def scans(request: Request, device: str = Query(min_length=1, max_length=64), scan_id: int | None = Query(default=None, ge=1, le=4294967295)):
    return {"items": request.app.state.repository.scans(device, scan_id), "source": "point_samples"}

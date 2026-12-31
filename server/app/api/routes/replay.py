from fastapi import APIRouter, HTTPException, Request

from ...replay.schemas import ReplayQuery
from ...replay.service import replay_events

router = APIRouter()


@router.get("/replay")
def replay(request: Request, query: ReplayQuery):
    try:
        return replay_events(request.app.state.repository, query.device, query.boot_id, query.after_id,
                             query.from_mono_ms, query.through_mono_ms, query.limit)
    except ValueError as exc:
        raise HTTPException(422, str(exc)) from exc

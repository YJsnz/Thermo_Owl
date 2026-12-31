"""Live telemetry WebSocket with cursor-based reconnect."""
from __future__ import annotations

import secrets
from urllib.parse import urlparse

from fastapi import APIRouter, WebSocket, WebSocketDisconnect

from ..calibration.router import get_control_token, is_allowed_origin, is_loopback_host

router = APIRouter()


@router.websocket("/ws/events")
async def event_stream(ws: WebSocket):
    if not is_loopback_host(ws.client.host if ws.client else None):
        await ws.close(code=1008); return
    origin = ws.headers.get("origin")
    if origin and not is_allowed_origin(origin, ws.headers.get("host")):
        await ws.close(code=1008); return
    token = ws.query_params.get("token") or ws.headers.get("x-thermo-token") or ws.cookies.get("thermo_session", "")
    if not secrets.compare_digest(token, get_control_token()):
        await ws.close(code=1008); return
    try:
        after_id = max(0, int(ws.query_params.get("after_id", "0")))
    except ValueError:
        await ws.close(code=1008); return
    await ws.accept()
    app = ws.scope["app"]
    repo = app.state.repository
    hub = app.state.event_hub
    token_id, queue = hub.subscribe()
    try:
        for event in repo.events_after(after_id, 2000):
            if event["event_id"] > after_id:
                await ws.send_json(event)
                after_id = event["event_id"]
        while True:
            event = await queue.get()
            if event["event_id"] <= after_id:
                continue
            await ws.send_json(event)
            after_id = event["event_id"]
    except WebSocketDisconnect:
        pass
    finally:
        hub.unsubscribe(token_id)

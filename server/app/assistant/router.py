"""FastAPI routes for secure server-side DeepSeek assistant configuration and chat."""
from __future__ import annotations

import collections
import contextlib
import json
import secrets
import threading
import time
from typing import Any

from fastapi import APIRouter, HTTPException, Request
from pydantic import BaseModel

from ..calibration.router import get_control_token

router = APIRouter()

MAX_BODY_BYTES = 16_384
RATE_LIMIT_WINDOW_S = 60.0
RATE_LIMIT_MAX_CALLS = 30
MAX_INFLIGHT_CALLS = 4

_rate_lock = threading.Lock()
_rate_hits: collections.deque[float] = collections.deque()
_inflight_sem = threading.BoundedSemaphore(MAX_INFLIGHT_CALLS)


@contextlib.contextmanager
def _acquire_inflight():
    if not _inflight_sem.acquire(blocking=False):
        raise HTTPException(status_code=429, detail="并发模型请求已达上限，请稍后重试")
    try:
        yield
    finally:
        _inflight_sem.release()


class AssistantConfigReq(BaseModel):
    api_key: str | None = None
    model: str | None = None
    clear: bool = False


def _require_control_auth(request: Request) -> None:
    token = (
        request.headers.get("x-thermo-token")
        or request.cookies.get("thermo_session")
        or ""
    )
    if not token or not secrets.compare_digest(token, get_control_token()):
        raise HTTPException(status_code=403, detail="需要本机会话令牌才可访问 DeepSeek 助手")


def _check_rate_limit() -> None:
    now = time.monotonic()
    with _rate_lock:
        while _rate_hits and now - _rate_hits[0] > RATE_LIMIT_WINDOW_S:
            _rate_hits.popleft()
        if len(_rate_hits) >= RATE_LIMIT_MAX_CALLS:
            raise HTTPException(status_code=429, detail="助手请求过于频繁，请稍后重试")
        _rate_hits.append(now)


def _validate_body_size(body: dict[str, Any]) -> None:
    try:
        raw = json.dumps(body, ensure_ascii=False).encode("utf-8")
    except (TypeError, ValueError) as exc:
        raise HTTPException(status_code=422, detail="请求体必须是合法 JSON") from exc
    if len(raw) > MAX_BODY_BYTES:
        raise HTTPException(status_code=413, detail=f"请求体超过 {MAX_BODY_BYTES} 字节上限")


@router.get("/config")
def get_config(request: Request) -> dict[str, Any]:
    _require_control_auth(request)
    return request.app.state.assistant_service.get_status()


@router.post("/config")
def update_config(request: Request, req: AssistantConfigReq) -> dict[str, Any]:
    _require_control_auth(request)
    try:
        return request.app.state.assistant_service.update_config(
            api_key=req.api_key,
            model=req.model,
            clear=req.clear,
        )
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc


@router.post("/test")
def test_connection(request: Request) -> dict[str, Any]:
    _require_control_auth(request)
    _check_rate_limit()
    with _acquire_inflight():
        return request.app.state.assistant_service.test_connection()


@router.post("/environment-advice")
def environment_advice(request: Request, body: dict[str, Any]) -> dict[str, Any]:
    _require_control_auth(request)
    _validate_body_size(body)
    _check_rate_limit()
    with _acquire_inflight():
        return request.app.state.assistant_service.environment_advice(body, getattr(request.app.state, "repository", None))


@router.post("/scheduler-agent")
def scheduler_agent(request: Request, body: dict[str, Any]) -> dict[str, Any]:
    _require_control_auth(request)
    _validate_body_size(body)
    _check_rate_limit()
    with _acquire_inflight():
        return request.app.state.assistant_service.scheduler_agent(body, getattr(request.app.state, "repository", None))


@router.post("/chat")
def assistant_chat(request: Request, body: dict[str, Any]) -> dict[str, Any]:
    _require_control_auth(request)
    _validate_body_size(body)
    _check_rate_limit()
    with _acquire_inflight():
        return request.app.state.assistant_service.chat(body, getattr(request.app.state, "repository", None))

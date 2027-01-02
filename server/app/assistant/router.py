"""FastAPI routes for secure server-side DeepSeek assistant configuration and chat."""
from __future__ import annotations

import secrets
from typing import Any

from fastapi import APIRouter, HTTPException, Request
from pydantic import BaseModel

from ..calibration.router import get_control_token

router = APIRouter()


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
        raise HTTPException(status_code=403, detail="需要本机会话令牌才可修改 DeepSeek 配置")


@router.get("/config")
def get_config(request: Request) -> dict[str, Any]:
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
    return request.app.state.assistant_service.test_connection()


@router.post("/environment-advice")
def environment_advice(request: Request, body: dict[str, Any]) -> dict[str, Any]:
    return request.app.state.assistant_service.environment_advice(body, getattr(request.app.state, "repository", None))


@router.post("/scheduler-agent")
def scheduler_agent(request: Request, body: dict[str, Any]) -> dict[str, Any]:
    return request.app.state.assistant_service.scheduler_agent(body, getattr(request.app.state, "repository", None))


@router.post("/chat")
def assistant_chat(request: Request, body: dict[str, Any]) -> dict[str, Any]:
    return request.app.state.assistant_service.chat(body, getattr(request.app.state, "repository", None))

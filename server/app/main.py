"""Thermo_Owl local calibration and telemetry FastAPI server."""
from __future__ import annotations

from contextlib import asynccontextmanager
from pathlib import Path

from fastapi import FastAPI, Request
from fastapi.responses import HTMLResponse, JSONResponse
from fastapi.staticfiles import StaticFiles

from .calibration.router import (
    bridge,
    get_control_token,
    is_allowed_origin,
    is_loopback_host,
    router as calibration_router,
)
from .api.routes import commands, env, events, experiments, health, points, replay
from .api.websocket import router as websocket_router
from .assistant.router import router as assistant_router
from .assistant.service import AssistantService
from .config import Settings
from .lifecycle import build_lifespan

ROOT = Path(__file__).resolve().parents[2]
STATIC_DIR = Path(__file__).resolve().parent / "calibration" / "static"
BRANDING_DIR = ROOT / "docs" / "assets" / "branding"


def create_app(settings: Settings | None = None, mqtt_factory=None) -> FastAPI:
    settings = settings or Settings.from_env()
    service_lifespan = build_lifespan(settings, mqtt_factory)

    @asynccontextmanager
    async def lifespan(app: FastAPI):
        try:
            async with service_lifespan(app):
                yield
        finally:
            bridge.disconnect()

    app = FastAPI(
        title="Thermo_Owl Workbench and Telemetry API",
        version="0.2.0",
        lifespan=lifespan,
    )
    app.state.control_token = get_control_token()
    app.state.assistant_service = AssistantService()

    @app.middleware("http")
    async def loopback_origin_guard(request: Request, call_next):
        client_host = request.client.host if request.client else None
        if not is_loopback_host(client_host):
            return JSONResponse({"detail": "仅允许本机回环地址访问"}, status_code=403)
        origin = request.headers.get("origin")
        if origin and not is_allowed_origin(origin, request.headers.get("host")):
            return JSONResponse({"detail": "拒绝跨源请求"}, status_code=403)
        sec_fetch_site = (request.headers.get("sec-fetch-site") or "").lower()
        if request.method not in ("GET", "HEAD", "OPTIONS") and sec_fetch_site not in ("", "same-origin", "none"):
            return JSONResponse({"detail": "拒绝跨站写请求"}, status_code=403)
        return await call_next(request)

    app.include_router(calibration_router)
    for route in (health.router, env.router, points.router, events.router, replay.router, experiments.router, commands.router):
        app.include_router(route, prefix="/api/v1")
    app.include_router(websocket_router, prefix="/api/v1")
    app.include_router(assistant_router, prefix="/api/v1/assistant")

    if BRANDING_DIR.exists():
        app.mount("/assets/branding", StaticFiles(directory=str(BRANDING_DIR)), name="branding")
    if STATIC_DIR.exists():
        app.mount("/static", StaticFiles(directory=str(STATIC_DIR)), name="static")

    @app.get("/")
    def serve_workbench() -> HTMLResponse:
        index = STATIC_DIR / "index.html"
        token = get_control_token()
        html = index.read_text(encoding="utf-8").replace(
            "</head>",
            f'  <meta name="thermo-token" content="{token}" />\n</head>',
            1,
        )
        resp = HTMLResponse(content=html)
        resp.set_cookie(key="thermo_session", value=token, httponly=True, samesite="strict")
        return resp

    return app


app = create_app()

"""Thermo_Owl local FastAPI workbench server."""
from __future__ import annotations

from contextlib import asynccontextmanager
from pathlib import Path

from fastapi import FastAPI
from fastapi.responses import FileResponse
from fastapi.staticfiles import StaticFiles

from .calibration.router import bridge, router as calibration_router

ROOT = Path(__file__).resolve().parents[2]
STATIC_DIR = Path(__file__).resolve().parent / "calibration" / "static"
BRANDING_DIR = ROOT / "docs" / "assets" / "branding"


@asynccontextmanager
async def lifespan(_: FastAPI):
    yield
    bridge.disconnect()


app = FastAPI(
    title="Thermo_Owl Gimbal Calibration Workbench",
    version="0.1.0",
    lifespan=lifespan,
)
app.include_router(calibration_router)

if BRANDING_DIR.exists():
    app.mount("/assets/branding", StaticFiles(directory=str(BRANDING_DIR)), name="branding")
if STATIC_DIR.exists():
    app.mount("/static", StaticFiles(directory=str(STATIC_DIR)), name="static")


@app.get("/")
def serve_workbench() -> FileResponse:
    index = STATIC_DIR / "index.html"
    return FileResponse(str(index))

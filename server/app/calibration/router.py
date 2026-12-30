"""FastAPI routes for gimbal control and ground-plane calibration."""
from __future__ import annotations

from typing import Any

from fastapi import APIRouter, HTTPException, WebSocket, WebSocketDisconnect
from pydantic import BaseModel, Field

from .serial_bridge import GimbalSerialBridge
from .solver import (
    DEFAULT_PAN_AXIS,
    DEFAULT_TILT_AXIS,
    evaluate_validation,
    solve_extrinsics,
    solve_homography,
)
from .store import CalibrationStore

router = APIRouter(prefix="/api/v1")

bridge = GimbalSerialBridge()
store = CalibrationStore()


class ConnectReq(BaseModel):
    port: str
    baud: int = 115200


class JogReq(BaseModel):
    dpan_deg: float = 0.0
    dtilt_deg: float = 0.0


class GotoReq(BaseModel):
    pan_deg: float
    tilt_deg: float


class SquareReq(BaseModel):
    laps: int = Field(default=1, ge=1, le=5)


class SpeedReq(BaseModel):
    deg_s: int = Field(ge=20, le=120)


class RawReq(BaseModel):
    command: str


class SolveReq(BaseModel):
    control_points: list[dict[str, Any]]
    init_height_mm: float = 750.0
    init_tilt_ref_deg: float = 35.0
    init_pan_offset_deg: float = 0.0


class ValidateReq(BaseModel):
    validation_points: list[dict[str, Any]]
    max_allowed_rmse_mm: float = 35.0
    max_allowed_err_mm: float = 50.0


class SaveCalReq(BaseModel):
    device_id: str = "esp32-gimbal-01"
    clearance_verified: bool = True
    notes: str = ""
    geometry: dict[str, Any]
    control_points: list[dict[str, Any]]
    validation_points: list[dict[str, Any]]
    pan: dict[str, int] | None = None
    tilt: dict[str, int] | None = None
    activate: bool = True
    apply_to_device: bool = False


class GotoGroundReq(BaseModel):
    x_mm: float
    y_mm: float
    geometry: dict[str, Any]


class ApplyCornersReq(BaseModel):
    corners: list[dict[str, Any]]
    geometry: dict[str, Any] | None = None


class SolveHomogReq(BaseModel):
    corners: list[dict[str, Any]]
    center_point: dict[str, Any] | None = None


class ApplyHomogReq(BaseModel):
    homography: dict[str, Any]
    geometry: dict[str, Any] | None = None


@router.get("/gimbal/ports")
def list_serial_ports() -> dict[str, Any]:
    return {"ports": bridge.list_ports()}


@router.get("/gimbal/status")
def get_gimbal_status() -> dict[str, Any]:
    return {"status": bridge.get_status(), "logs": bridge.get_logs(80)}


@router.post("/gimbal/connect")
def connect_gimbal(req: ConnectReq) -> dict[str, Any]:
    try:
        st = bridge.connect(req.port, req.baud)
        return {"status": st}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/disconnect")
def disconnect_gimbal() -> dict[str, Any]:
    return {"status": bridge.disconnect()}


@router.post("/gimbal/init")
def init_gimbal() -> dict[str, Any]:
    try:
        return {"status": bridge.init_and_arm()}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/stop")
def stop_gimbal() -> dict[str, Any]:
    try:
        bridge.send_raw("STOP")
        return {"status": bridge.get_status()}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/home")
def home_gimbal() -> dict[str, Any]:
    try:
        return {"status": bridge.home()}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/jog")
def jog_gimbal(req: JogReq) -> dict[str, Any]:
    try:
        return {"status": bridge.jog(req.dpan_deg, req.dtilt_deg)}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/goto")
def goto_gimbal(req: GotoReq) -> dict[str, Any]:
    try:
        return {"status": bridge.goto(req.pan_deg, req.tilt_deg)}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/goto-ground")
def goto_ground(req: GotoGroundReq) -> dict[str, Any]:
    try:
        return {"status": bridge.goto_ground_point(req.x_mm, req.y_mm, req.geometry)}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/aim")
def aim_gimbal(req: GotoReq) -> dict[str, Any]:
    try:
        return {"status": bridge.aim(req.pan_deg, req.tilt_deg)}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/apply-homography")
def apply_homography_route(req: ApplyHomogReq) -> dict[str, Any]:
    try:
        bridge.apply_homography(req.homography)
        if req.geometry:
            bridge.apply_geometry(req.geometry)
        return {"status": bridge.get_status(), "mode": "homography"}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/apply-corners")
def apply_corners(req: ApplyCornersReq) -> dict[str, Any]:
    try:
        bridge.apply_square_corners(req.corners)
        if req.geometry:
            bridge.apply_geometry(req.geometry)
        return {"status": bridge.get_status(), "applied_corners": len(req.corners)}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/square")
def run_square(req: SquareReq) -> dict[str, Any]:
    try:
        return {"status": bridge.square(req.laps)}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/corners")
def run_corners() -> dict[str, Any]:
    try:
        return {"status": bridge.corners()}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/start")
def run_start_scan() -> dict[str, Any]:
    try:
        return {"status": bridge.start_scan()}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/sqspeed")
def set_sqspeed(req: SpeedReq) -> dict[str, Any]:
    try:
        bridge.send_raw(f"SQSPEED {req.deg_s}")
        return {"status": bridge.get_status()}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/gimbal/raw")
def send_raw(req: RawReq) -> dict[str, Any]:
    try:
        reply = bridge.send_raw(req.command)
        return {"reply": reply, "status": bridge.get_status()}
    except Exception as exc:
        raise HTTPException(status_code=400, detail=str(exc)) from exc


@router.post("/calibration/solve-homography")
def solve_calibration_homography(req: SolveHomogReq) -> dict[str, Any]:
    try:
        return solve_homography(req.corners, center_point=req.center_point)
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc


@router.post("/calibration/solve")
def solve_calibration(req: SolveReq) -> dict[str, Any]:
    try:
        return solve_extrinsics(
            req.control_points,
            init_height_mm=req.init_height_mm,
            init_tilt_ref_deg=req.init_tilt_ref_deg,
            init_pan_offset_deg=req.init_pan_offset_deg,
        )
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc


@router.post("/calibration/validate")
def validate_calibration(req: ValidateReq) -> dict[str, Any]:
    try:
        return evaluate_validation(
            req.validation_points,
            max_allowed_rmse_mm=req.max_allowed_rmse_mm,
            max_allowed_err_mm=req.max_allowed_err_mm,
        )
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc


@router.post("/calibration/save")
def save_calibration(req: SaveCalReq) -> dict[str, Any]:
    try:
        eval_res = evaluate_validation(req.validation_points)
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc

    pkg = {
        "schema_version": "1.0",
        "cal_id": 1,
        "device_id": req.device_id,
        "created_at": "",
        "clearance_verified": bool(req.clearance_verified),
        "notes": req.notes,
        "pan": req.pan or DEFAULT_PAN_AXIS,
        "tilt": req.tilt or DEFAULT_TILT_AXIS,
        "geometry": req.geometry,
        "control_points": req.control_points,
        "validation_points": eval_res["validation_points"],
        "validation_rmse_mm": eval_res["validation_rmse_mm"],
        "validation_max_err_mm": eval_res["validation_max_err_mm"],
        "validation_passed": eval_res["validation_passed"],
    }
    saved = store.save_version(pkg, activate=req.activate)

    applied = False
    if req.apply_to_device and saved["is_active"] and bridge.get_status()["connected"]:
        if len(req.control_points) == 4 and all(p.get("pan_deg") is not None for p in req.control_points):
            bridge.apply_square_corners(req.control_points)
        bridge.apply_geometry(req.geometry)
        applied = True

    return {**saved, "applied_to_device": applied}


@router.get("/calibration/versions")
def list_calibration_versions() -> dict[str, Any]:
    return {"versions": store.list_versions(), "active": store.get_active()}


@router.get("/calibration/versions/{cal_id}")
def get_calibration_version(cal_id: int) -> dict[str, Any]:
    item = store.get_version(cal_id)
    if not item:
        raise HTTPException(status_code=404, detail="标定版本不存在")
    return item


@router.websocket("/ws/gimbal")
async def ws_gimbal(ws: WebSocket) -> None:
    await ws.accept()
    try:
        while True:
            msg = await ws.receive_json()
            kind = str(msg.get("type", "")).lower()
            try:
                if kind == "aim":
                    st = bridge.aim(float(msg["pan_deg"]), float(msg["tilt_deg"]))
                elif kind == "jog":
                    st = bridge.aim_jog(float(msg.get("dpan_deg", 0.0)), float(msg.get("dtilt_deg", 0.0)))
                elif kind == "stop":
                    bridge.send_raw("STOP")
                    st = bridge.get_status()
                else:
                    st = bridge.get_status()
                await ws.send_json({"ok": True, "status": st})
            except Exception as exc:
                await ws.send_json({"ok": False, "error": str(exc), "status": bridge.get_status()})
    except WebSocketDisconnect:
        return

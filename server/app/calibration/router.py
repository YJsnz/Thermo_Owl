"""FastAPI routes for gimbal control and ground-plane calibration."""
from __future__ import annotations

import secrets
from typing import Any
from urllib.parse import urlparse

from fastapi import APIRouter, HTTPException, WebSocket, WebSocketDisconnect
from pydantic import BaseModel, Field

from .serial_bridge import DeviceCommandError, GimbalSerialBridge
from .solver import (
    DEFAULT_PAN_AXIS,
    DEFAULT_TILT_AXIS,
    evaluate_validation,
    solve_extrinsics,
    solve_homography,
)
from .store import CalibrationStore
from .thermal_scan import ThermalScanRunner
from .validator import (
    geometries_equal,
    corners_equal,
    homographies_equal,
    validate_calibration_package,
    validate_corners_payload,
    validate_geometry,
    validate_homography_payload,
    verify_homography_matches_control_points,
)

router = APIRouter(prefix="/api/v1")

bridge = GimbalSerialBridge()
store = CalibrationStore()
thermal_runner = ThermalScanRunner(bridge, store=store)
_saved_ir = store.get_ir_offset()
if _saved_ir:
    bridge.state["ir_offset_pan_deg"] = _saved_ir["offset_pan_deg"]
    bridge.state["ir_offset_tilt_deg"] = _saved_ir["offset_tilt_deg"]

CONTROL_TOKEN = secrets.token_urlsafe(24)
LOOPBACK_HOSTS = {"127.0.0.1", "::1", "localhost", "testclient"}


def get_control_token() -> str:
    return CONTROL_TOKEN


def is_loopback_host(host: str | None) -> bool:
    if not host:
        return False
    norm = host.strip().lower()
    if norm.startswith("[") and norm.endswith("]"):
        norm = norm[1:-1]
    return norm in LOOPBACK_HOSTS


def is_allowed_origin(origin: str | None, request_host: str | None) -> bool:
    """Validate that an Origin header (if present) is a same-origin loopback URL."""
    if not origin:
        return True
    parsed = urlparse(origin)
    if parsed.scheme not in ("http", "https"):
        return False
    if not is_loopback_host(parsed.hostname):
        return False
    if request_host and parsed.netloc.lower() != request_host.lower():
        return False
    return True


def _raise_bridge_error(exc: Exception) -> None:
    if isinstance(exc, PermissionError):
        raise HTTPException(status_code=409, detail=str(exc)) from exc
    if isinstance(exc, DeviceCommandError):
        code = 502 if exc.delivery == "timeout" else 409
        raise HTTPException(status_code=code, detail=str(exc)) from exc
    if isinstance(exc, ValueError):
        raise HTTPException(status_code=422, detail=str(exc)) from exc
    raise HTTPException(status_code=400, detail=str(exc)) from exc


class ConnectReq(BaseModel):
    port: str
    baud: int = 115200


class JogReq(BaseModel):
    dpan_deg: float = 0.0
    dtilt_deg: float = 0.0


class GotoReq(BaseModel):
    pan_deg: float
    tilt_deg: float


class IrOffsetReq(BaseModel):
    dpan_deg: float
    dtilt_deg: float


class ThermalScanStartReq(BaseModel):
    homography: dict[str, Any] | None = None
    cal_id: int | None = None
    clearance_verified: bool = False
    allow_unverified_preview: bool = False
    rows: int = Field(default=7, ge=2, le=10)
    cols: int = Field(default=7, ge=2, le=10)
    use_ir_offset: bool = True
    settle_ms: int = Field(default=450, ge=100, le=5000)
    ir_wait_ms: int = Field(default=650, ge=100, le=5000)
    corners_only: bool = False
    use_mpc: bool = False
    backlash_pan_deg: float = Field(default=0.8, ge=0.0, le=5.0)
    backlash_tilt_deg: float = Field(default=0.6, ge=0.0, le=5.0)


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
    control_points: list[dict[str, Any]] | None = None
    max_allowed_rmse_mm: float = 35.0
    max_allowed_err_mm: float = 50.0


class SaveCalReq(BaseModel):
    device_id: str = "esp32-gimbal-01"
    clearance_verified: bool = False
    notes: str = ""
    geometry: dict[str, Any]
    control_points: list[dict[str, Any]]
    validation_points: list[dict[str, Any]]
    homography: dict[str, Any] | None = None
    pan: dict[str, int] | None = None
    tilt: dict[str, int] | None = None
    activate: bool = False
    apply_to_device: bool = False


class GotoGroundReq(BaseModel):
    x_mm: float
    y_mm: float
    geometry: dict[str, Any]


class ApplyCornersReq(BaseModel):
    corners: list[dict[str, Any]] | None = None
    geometry: dict[str, Any] | None = None
    clearance_verified: bool = False
    cal_id: int | None = None
    allow_unverified_preview: bool = False


class SolveHomogReq(BaseModel):
    corners: list[dict[str, Any]]
    center_point: dict[str, Any] | None = None


class ApplyHomogReq(BaseModel):
    homography: dict[str, Any] | None = None
    geometry: dict[str, Any] | None = None
    clearance_verified: bool = False
    cal_id: int | None = None
    allow_unverified_preview: bool = False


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
        _raise_bridge_error(exc)


@router.post("/gimbal/disconnect")
def disconnect_gimbal() -> dict[str, Any]:
    thermal_runner.stop_scan()
    return bridge.disconnect()


@router.post("/gimbal/init")
def init_gimbal() -> dict[str, Any]:
    try:
        return {"status": bridge.init_and_arm()}
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/arm")
def arm_gimbal() -> dict[str, Any]:
    try:
        return {"status": bridge.arm()}
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/stop")
def stop_gimbal() -> dict[str, Any]:
    thermal_runner.stop_scan()
    return bridge.stop(reason="http_stop")


@router.post("/gimbal/home")
def home_gimbal() -> dict[str, Any]:
    try:
        return bridge.home()
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/jog")
def jog_gimbal(req: JogReq) -> dict[str, Any]:
    try:
        return bridge.jog(req.dpan_deg, req.dtilt_deg)
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/goto")
def goto_gimbal(req: GotoReq) -> dict[str, Any]:
    try:
        return bridge.goto(req.pan_deg, req.tilt_deg)
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/goto-ground")
def goto_ground(req: GotoGroundReq) -> dict[str, Any]:
    geom_errs = validate_geometry(req.geometry)
    if geom_errs:
        raise HTTPException(status_code=422, detail="；".join(geom_errs[:5]))
    try:
        return bridge.goto_ground_point(req.x_mm, req.y_mm, req.geometry)
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/aim")
def aim_gimbal(req: GotoReq) -> dict[str, Any]:
    try:
        return bridge.aim(req.pan_deg, req.tilt_deg)
    except Exception as exc:
        _raise_bridge_error(exc)


@router.get("/gimbal/ir")
def read_ir() -> dict[str, Any]:
    try:
        return bridge.read_ir()
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/ir-offset")
def set_ir_offset(req: IrOffsetReq) -> dict[str, Any]:
    try:
        res = bridge.set_ir_offset(req.dpan_deg, req.dtilt_deg)
    except Exception as exc:
        _raise_bridge_error(exc)
    if not res.get("confirmed"):
        raise HTTPException(
            status_code=502,
            detail=f"设备未确认 IROFFSET（{res.get('delivery')}）：{res.get('reply')}",
        )
    store.save_ir_offset(req.dpan_deg, req.dtilt_deg)
    return res


def _resolve_scan_homography(req: ThermalScanStartReq) -> tuple[dict[str, Any], int | None]:
    _cal_state, stored_item = _check_apply_authorization(
        True if req.cal_id is not None else req.clearance_verified,
        req.cal_id,
        req.allow_unverified_preview,
    )
    if stored_item is not None:
        stored_hom = stored_item.get("homography")
        if stored_hom is None:
            raise HTTPException(status_code=422, detail=f"cal_id={req.cal_id} 未绑定单应矩阵，无法启动测温扫描。")
        if req.homography is not None and not homographies_equal(req.homography, stored_hom):
            raise HTTPException(status_code=422, detail="请求单应矩阵与 cal_id 已验收版本不一致，拒绝执行。")
        target_hom = stored_hom
        cal_id = int(stored_item["cal_id"])
    else:
        if req.homography is None:
            raise HTTPException(status_code=422, detail="预览扫描必须提供 homography 参数。")
        target_hom = req.homography
        cal_id = None
    errs = validate_homography_payload(target_hom)
    if errs:
        raise HTTPException(status_code=422, detail="；".join(errs[:5]))
    return target_hom, cal_id


@router.post("/thermal-scan/plan")
def preview_thermal_scan_plan(req: ThermalScanStartReq) -> dict[str, Any]:
    from .mpc_planner import default_mpc_config, eval_homography_deg, plan_scan_trajectory

    target_hom, _cal_id = _resolve_scan_homography(req)
    try:
        off_pan = float(bridge.state.get("ir_offset_pan_deg", -1.0)) if req.use_ir_offset else 0.0
        off_tilt = float(bridge.state.get("ir_offset_tilt_deg", 0.3)) if req.use_ir_offset else 0.0
        plan: list[dict[str, Any]] = []
        if req.corners_only:
            specs = [("TL", 0.0, 1.0), ("TR", 1.0, 1.0), ("BR", 1.0, 0.0), ("BL", 0.0, 0.0), ("CTR", 0.5, 0.5)]
            for idx, (label, u, v) in enumerate(specs):
                p, t = eval_homography_deg(target_hom, u, v)
                plan.append({
                    "point_id": idx + 1,
                    "label": label,
                    "u": u,
                    "v": v,
                    "pan_deg": round(p + off_pan, 2),
                    "tilt_deg": round(t + off_tilt, 2),
                })
        else:
            rows = max(2, min(10, int(req.rows)))
            cols = max(2, min(10, int(req.cols)))
            idx = 0
            for r in range(rows):
                v = r / max(1, rows - 1)
                c_range = range(cols) if (r % 2 == 0) else range(cols - 1, -1, -1)
                for c in c_range:
                    u = c / max(1, cols - 1)
                    p, t = eval_homography_deg(target_hom, u, v)
                    plan.append({
                        "point_id": idx + 1,
                        "row": r,
                        "col": c,
                        "u": round(u, 4),
                        "v": round(v, 4),
                        "pan_deg": round(p + off_pan, 2),
                        "tilt_deg": round(t + off_tilt, 2),
                    })
                    idx += 1
        cfg = default_mpc_config(
            backlash_pan_deg=req.backlash_pan_deg,
            backlash_tilt_deg=req.backlash_tilt_deg,
        )
        res = plan_scan_trajectory(
            homography=target_hom,
            waypoints=plan,
            off_pan=off_pan,
            off_tilt=off_tilt,
            start_pan=float(bridge.state.get("pan_deg", 0.0)),
            start_tilt=float(bridge.state.get("tilt_deg", 0.0)),
            cfg=cfg,
        )
        return {"summary": res["summary"], "waypoints": res["waypoints"]}
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/thermal-scan/start")
def start_thermal_scan(req: ThermalScanStartReq) -> dict[str, Any]:
    target_hom, cal_id = _resolve_scan_homography(req)
    try:
        return thermal_runner.start_scan(
            homography=target_hom,
            rows=req.rows,
            cols=req.cols,
            use_ir_offset=req.use_ir_offset,
            settle_ms=req.settle_ms,
            ir_wait_ms=req.ir_wait_ms,
            corners_only=req.corners_only,
            use_mpc=req.use_mpc,
            backlash_pan_deg=req.backlash_pan_deg,
            backlash_tilt_deg=req.backlash_tilt_deg,
            cal_id=cal_id,
        )
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/thermal-scan/stop")
def stop_thermal_scan() -> dict[str, Any]:
    thermal_runner.stop_scan()
    return bridge.stop(reason="thermal_scan_stop")


@router.get("/thermal-scan/state")
def get_thermal_scan_state() -> dict[str, Any]:
    return thermal_runner.get_state()


@router.get("/thermal-scan/history")
def list_thermal_scan_history() -> dict[str, Any]:
    return {"scans": store.list_thermal_scans()}


@router.get("/thermal-scan/history/{scan_id}")
def get_thermal_scan_history(scan_id: int) -> dict[str, Any]:
    item = store.get_thermal_scan(scan_id)
    if not item:
        raise HTTPException(status_code=404, detail="热场扫描记录不存在")
    return item


def _check_apply_authorization(
    clearance_verified: bool,
    cal_id: int | None,
    allow_unverified_preview: bool,
) -> tuple[str, dict[str, Any] | None]:
    if clearance_verified is not True:
        raise HTTPException(
            status_code=422,
            detail="必须先由操作者明确确认机械间隙无干涉（clearance_verified=true）。",
        )
    if cal_id is not None:
        item = store.get_version(cal_id)
        if not item:
            raise HTTPException(status_code=404, detail=f"标定版本 cal_id={cal_id} 不存在。")
        pkg = item["package"]
        if not (item["is_active"] and pkg.get("validation_passed") and pkg.get("clearance_verified")):
            raise HTTPException(
                status_code=422,
                detail="该标定版本未通过验证或未激活，禁止作为正式标定下发。",
            )
        if validate_calibration_package(pkg):
            raise HTTPException(status_code=422, detail="该标定版本未通过 schema 校验。")
        return "verified_active", item
    if not allow_unverified_preview:
        raise HTTPException(
            status_code=422,
            detail="未提供已激活的 cal_id 时，必须显式设置 allow_unverified_preview=true 才能下发预览。",
        )
    return "unverified_preview", None


@router.post("/gimbal/apply-homography")
def apply_homography_route(req: ApplyHomogReq) -> dict[str, Any]:
    cal_state, stored_item = _check_apply_authorization(
        req.clearance_verified, req.cal_id, req.allow_unverified_preview
    )
    if stored_item is not None:
        stored_hom = stored_item.get("homography")
        if stored_hom is None:
            raise HTTPException(status_code=422, detail=f"cal_id={req.cal_id} 未绑定单应矩阵，无法作为正式单应下发。")
        if req.homography is not None and not homographies_equal(req.homography, stored_hom):
            raise HTTPException(status_code=422, detail="请求单应矩阵与 cal_id 已验收版本不一致，拒绝下发。")
        target_hom = stored_hom
        target_geom = stored_item["package"]["geometry"]
        if req.geometry is not None and not geometries_equal(req.geometry, target_geom):
            raise HTTPException(status_code=422, detail="请求几何参数与 cal_id 已验收版本不一致，拒绝下发。")
    else:
        if req.homography is None:
            raise HTTPException(status_code=422, detail="预览下发必须提供 homography 参数。")
        target_hom = req.homography
        target_geom = req.geometry

    errs = validate_homography_payload(target_hom)
    if target_geom is not None:
        errs.extend(validate_geometry(target_geom))
    if errs:
        raise HTTPException(status_code=422, detail="；".join(errs[:5]))
    try:
        tx_epoch = bridge.get_control_epoch()
        res = bridge.apply_homography(target_hom, expected_epoch=tx_epoch)
        if target_geom is not None:
            res = bridge.apply_geometry(target_geom, expected_epoch=tx_epoch)
        return {
            **res,
            "mode": "homography",
            "calibration_state": cal_state,
        }
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/apply-corners")
def apply_corners(req: ApplyCornersReq) -> dict[str, Any]:
    cal_state, stored_item = _check_apply_authorization(
        req.clearance_verified, req.cal_id, req.allow_unverified_preview
    )
    if stored_item is not None:
        stored_corners = stored_item["package"]["control_points"]
        if len(stored_corners) != 4:
            raise HTTPException(status_code=422, detail=f"cal_id={req.cal_id} 控制点数量不为 4，无法按四角下发。")
        if req.corners is not None and not corners_equal(req.corners, stored_corners):
            raise HTTPException(status_code=422, detail="请求四角点与 cal_id 已验收版本不一致，拒绝下发。")
        target_corners = stored_corners
        target_geom = stored_item["package"]["geometry"]
        if req.geometry is not None and not geometries_equal(req.geometry, target_geom):
            raise HTTPException(status_code=422, detail="请求几何参数与 cal_id 已验收版本不一致，拒绝下发。")
    else:
        if req.corners is None:
            raise HTTPException(status_code=422, detail="预览下发必须提供 corners 参数。")
        target_corners = req.corners
        target_geom = req.geometry

    errs = validate_corners_payload(target_corners)
    if target_geom is not None:
        errs.extend(validate_geometry(target_geom))
    if errs:
        raise HTTPException(status_code=422, detail="；".join(errs[:5]))
    try:
        tx_epoch = bridge.get_control_epoch()
        res = bridge.apply_square_corners(target_corners, expected_epoch=tx_epoch)
        if target_geom is not None:
            res = bridge.apply_geometry(target_geom, expected_epoch=tx_epoch)
        return {
            **res,
            "applied_corners": len(target_corners),
            "calibration_state": cal_state,
        }
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/square")
def run_square(req: SquareReq) -> dict[str, Any]:
    try:
        return bridge.square(req.laps)
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/corners")
def run_corners() -> dict[str, Any]:
    try:
        return bridge.corners()
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/start")
def run_start_scan() -> dict[str, Any]:
    try:
        return bridge.start_scan()
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/sqspeed")
def set_sqspeed(req: SpeedReq) -> dict[str, Any]:
    try:
        return bridge.set_sqspeed(req.deg_s)
    except Exception as exc:
        _raise_bridge_error(exc)


@router.post("/gimbal/raw")
def send_raw(req: RawReq) -> dict[str, Any]:
    try:
        reply = bridge.send_raw(req.command)
        return {"reply": reply, "status": bridge.get_status()}
    except Exception as exc:
        _raise_bridge_error(exc)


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
            control_points=req.control_points,
        )
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc


@router.post("/calibration/save")
def save_calibration(req: SaveCalReq) -> dict[str, Any]:
    try:
        eval_res = evaluate_validation(req.validation_points, control_points=req.control_points)
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc

    pkg = {
        "schema_version": "1.0",
        "cal_id": 1,
        "device_id": req.device_id,
        "created_at": "pending",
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
    schema_errors = validate_calibration_package(pkg)
    if schema_errors:
        raise HTTPException(
            status_code=422,
            detail="标定包未通过 schema 校验：" + "；".join(schema_errors[:5]),
        )

    if req.homography is not None:
        hom_errs = validate_homography_payload(req.homography)
        hom_errs.extend(verify_homography_matches_control_points(req.homography, req.control_points))
        if hom_errs:
            raise HTTPException(
                status_code=422,
                detail="单应矩阵校验失败：" + "；".join(hom_errs[:5]),
            )

    try:
        saved = store.save_version(pkg, activate=req.activate, homography=req.homography)
    except ValueError as exc:
        raise HTTPException(status_code=422, detail=str(exc)) from exc

    applied = False
    apply_delivery = "skipped"
    apply_error = ""
    if req.apply_to_device and saved["is_active"] and bridge.get_status()["connected"]:
        try:
            tx_epoch = bridge.get_control_epoch()
            if req.homography is not None:
                bridge.apply_homography(req.homography, expected_epoch=tx_epoch)
            elif len(req.control_points) == 4 and all(p.get("pan_deg") is not None for p in req.control_points):
                bridge.apply_square_corners(req.control_points, expected_epoch=tx_epoch)
            bridge.apply_geometry(req.geometry, expected_epoch=tx_epoch)
            applied = True
            apply_delivery = "confirmed"
        except DeviceCommandError as exc:
            apply_delivery = exc.delivery
            apply_error = str(exc)
        except Exception as exc:
            apply_delivery = "rejected"
            apply_error = str(exc)

    return {
        **saved,
        "applied_to_device": applied,
        "device_apply_delivery": apply_delivery,
        "device_apply_error": apply_error,
    }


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
    client_host = ws.client.host if ws.client else None
    if not is_loopback_host(client_host):
        await ws.close(code=1008)
        return
    origin = ws.headers.get("origin")
    req_host = ws.headers.get("host")
    if origin and not is_allowed_origin(origin, req_host):
        await ws.close(code=1008)
        return
    token = (
        ws.query_params.get("token")
        or ws.headers.get("x-thermo-token")
        or ws.cookies.get("thermo_session")
        or ""
    )
    if not secrets.compare_digest(token, CONTROL_TOKEN):
        await ws.close(code=1008)
        return

    await ws.accept()
    ws_id, ws_epoch = bridge.register_ws_client()
    try:
        while True:
            msg = await ws.receive_json()
            kind = str(msg.get("type", "")).lower()
            try:
                if kind in ("heartbeat", "ping"):
                    bridge.touch_client_lease()
                    await ws.send_json({"ok": True, "status": bridge.get_status()})
                elif kind == "stop":
                    res = bridge.stop(reason="ws_stop")
                    await ws.send_json({"ok": True, **res})
                elif kind in ("aim", "jog"):
                    if not bridge.is_ws_epoch_valid(ws_epoch):
                        await ws.send_json(
                            {
                                "ok": False,
                                "revoked": True,
                                "error": "会话已因急停或重新授权而撤销，请先显式重新授权后再恢复操作。",
                                "status": bridge.get_status(),
                            }
                        )
                        continue
                    if kind == "aim":
                        res = bridge.aim(float(msg["pan_deg"]), float(msg["tilt_deg"]))
                    else:
                        res = bridge.aim_jog(
                            float(msg.get("dpan_deg", 0.0)), float(msg.get("dtilt_deg", 0.0))
                        )
                    await ws.send_json({"ok": True, **res})
                else:
                    await ws.send_json({"ok": True, "status": bridge.get_status()})
            except Exception as exc:
                await ws.send_json(
                    {"ok": False, "error": str(exc), "status": bridge.get_status()}
                )
    except WebSocketDisconnect:
        return
    finally:
        bridge.unregister_ws_client(ws_id)

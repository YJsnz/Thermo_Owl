"""Thread-safe 6x6 / 5-point calibrated infrared thermal scan runner and IDW field builder."""
from __future__ import annotations

import math
import threading
import time
from typing import Any

from .mpc_planner import default_mpc_config, plan_scan_trajectory
from .serial_bridge import DeviceCommandError, GimbalSerialBridge


def eval_homography_deg(homography: dict[str, Any], u: float, v: float) -> tuple[float, float]:
    """Evaluate 3x3 ray-plane homography matching frontend evalHomLocal."""
    h = homography.get("h")
    if not isinstance(h, (list, tuple)) or len(h) < 8:
        raise ValueError("无效的单应矩阵 homography.h")
    tref_deg = float(homography.get("tref_deg", 0.0))
    a = float(h[0]) * u + float(h[1]) * v + float(h[2])
    b = float(h[3]) * u + float(h[4]) * v + float(h[5])
    w = float(h[6]) * u + float(h[7]) * v + 1.0
    if not (math.isfinite(a) and math.isfinite(b) and math.isfinite(w)) or w <= 0.05:
        raise ValueError(f"目标点 (u={u:.2f}, v={v:.2f}) 投影奇异或超出视场")
    pan_rad = math.atan(a / w)
    tilt_rad = math.atan((b / w) * math.cos(pan_rad))
    return (math.degrees(pan_rad), math.degrees(tilt_rad) + tref_deg)


def reconstruct_idw_grid(
    points: list[dict[str, Any]],
    grid_w: int = 31,
    grid_h: int = 21,
    eps_u: float = 0.06,
    support_r: float = 0.45,
) -> dict[str, Any]:
    """Regularized IDW over normalized [0,1]x[0,1] workspace. Uncovered cells remain None."""
    valid_pts = [p for p in points if p.get("valid") and p.get("t_obj_c") is not None]
    if not valid_pts:
        return {
            "width": grid_w,
            "height": grid_h,
            "grid": [[None for _ in range(grid_w)] for _ in range(grid_h)],
            "t_min_c": None,
            "t_max_c": None,
            "t_amb_c": None,
            "hotspot": None,
        }

    t_vals = [float(p["t_obj_c"]) for p in valid_pts]
    t_min = min(t_vals)
    t_max = max(t_vals)
    amb_vals = [float(p["t_amb_c"]) for p in valid_pts if p.get("t_amb_c") is not None]
    t_amb = sum(amb_vals) / len(amb_vals) if amb_vals else None
    hot = max(valid_pts, key=lambda p: float(p["t_obj_c"]))

    eps2 = eps_u * eps_u
    sr2 = support_r * support_r
    grid: list[list[float | None]] = []
    for gy in range(grid_h):
        v = gy / max(1, grid_h - 1)
        row: list[float | None] = []
        for gx in range(grid_w):
            u = gx / max(1, grid_w - 1)
            w_sum = 0.0
            wt_sum = 0.0
            exact_val: float | None = None
            for p in valid_pts:
                du = u - float(p["u"])
                dv = v - float(p["v"])
                d2 = du * du + dv * dv
                if d2 < 1e-6:
                    exact_val = float(p["t_obj_c"])
                    break
                if d2 <= sr2:
                    w = 1.0 / (d2 + eps2)
                    w_sum += w
                    wt_sum += w * float(p["t_obj_c"])
            if exact_val is not None:
                row.append(round(exact_val, 2))
            elif w_sum > 1e-9:
                row.append(round(wt_sum / w_sum, 2))
            else:
                row.append(None)
        grid.append(row)

    return {
        "width": grid_w,
        "height": grid_h,
        "grid": grid,
        "t_min_c": round(t_min, 2),
        "t_max_c": round(t_max, 2),
        "t_amb_c": round(t_amb, 2) if t_amb is not None else None,
        "hotspot": {
            "u": hot["u"],
            "v": hot["v"],
            "pan_deg": hot["pan_deg"],
            "tilt_deg": hot["tilt_deg"],
            "t_obj_c": hot["t_obj_c"],
        },
    }


class ThermalScanRunner:
    """Runs calibrated serpentine thermal scans on a background thread."""

    def __init__(self, bridge: GimbalSerialBridge, store: Any = None) -> None:
        self._bridge = bridge
        self._store = store
        self._active_cal_id: int | None = None
        self._lock = threading.RLock()
        self._cancel_evt = threading.Event()
        self._thread: threading.Thread | None = None
        self._state: dict[str, Any] = {
            "running": False,
            "mode": "IDLE",
            "total": 0,
            "done": 0,
            "current_index": -1,
            "use_ir_offset": True,
            "offset_pan_deg": -1.0,
            "offset_tilt_deg": 0.3,
            "elapsed_s": 0.0,
            "points": [],
            "field": reconstruct_idw_grid([]),
            "error": "",
        }

    def start_scan(
        self,
        homography: dict[str, Any],
        rows: int = 7,
        cols: int = 7,
        use_ir_offset: bool = True,
        settle_ms: int = 450,
        ir_wait_ms: int = 650,
        corners_only: bool = False,
        use_mpc: bool = False,
        backlash_pan_deg: float = 0.8,
        backlash_tilt_deg: float = 0.6,
    ) -> dict[str, Any]:
        with self._lock:
            if self._state["running"]:
                raise RuntimeError("红外扫描正在进行中，请先停止当前扫描。")
            if not self._bridge.state.get("connected"):
                raise RuntimeError("请先连接云台串口。")
            if not self._bridge.state.get("armed"):
                raise RuntimeError("云台尚未授权（ARM），请先点击 INIT & ARM 或 重新授权 ARM。")

            off_pan = float(self._bridge.state.get("ir_offset_pan_deg", -1.0)) if use_ir_offset else 0.0
            off_tilt = float(self._bridge.state.get("ir_offset_tilt_deg", 0.3)) if use_ir_offset else 0.0

            plan: list[dict[str, Any]] = []
            if corners_only:
                specs = [
                    ("TL", 0.0, 1.0),
                    ("TR", 1.0, 1.0),
                    ("BR", 1.0, 0.0),
                    ("BL", 0.0, 0.0),
                    ("CTR", 0.5, 0.5),
                ]
                for idx, (label, u, v) in enumerate(specs):
                    p, t = eval_homography_deg(homography, u, v)
                    plan.append({
                        "point_id": idx + 1,
                        "label": label,
                        "u": u,
                        "v": v,
                        "pan_deg": round(p + off_pan, 2),
                        "tilt_deg": round(t + off_tilt, 2),
                        "t_obj_c": None,
                        "t_amb_c": None,
                        "valid": False,
                    })
                mode = "CORNERS_5PT"
            else:
                rows = max(2, min(10, int(rows)))
                cols = max(2, min(10, int(cols)))
                idx = 0
                for r in range(rows):
                    v = r / max(1, rows - 1)
                    c_range = range(cols) if (r % 2 == 0) else range(cols - 1, -1, -1)
                    for c in c_range:
                        u = c / max(1, cols - 1)
                        p, t = eval_homography_deg(homography, u, v)
                        plan.append({
                            "point_id": idx + 1,
                            "row": r,
                            "col": c,
                            "u": round(u, 4),
                            "v": round(v, 4),
                            "pan_deg": round(p + off_pan, 2),
                            "tilt_deg": round(t + off_tilt, 2),
                            "t_obj_c": None,
                            "t_amb_c": None,
                            "valid": False,
                        })
                        idx += 1
                mode = f"GRID_{rows}x{cols}"

            segments: list[dict[str, Any]] | None = None
            mpc_summary: dict[str, Any] | None = None
            if use_mpc:
                cur_pan = float(self._bridge.state.get("pan_deg", 0.0))
                cur_tilt = float(self._bridge.state.get("tilt_deg", 0.0))
                cfg = default_mpc_config(
                    backlash_pan_deg=backlash_pan_deg,
                    backlash_tilt_deg=backlash_tilt_deg,
                )
                mpc_plan = plan_scan_trajectory(
                    homography=homography,
                    waypoints=plan,
                    off_pan=off_pan,
                    off_tilt=off_tilt,
                    start_pan=cur_pan,
                    start_tilt=cur_tilt,
                    cfg=cfg,
                )
                plan = mpc_plan["waypoints"]
                segments = mpc_plan["segments"]
                mpc_summary = mpc_plan["summary"]

            self._cancel_evt.clear()
            self._state = {
                "running": True,
                "mode": mode,
                "total": len(plan),
                "done": 0,
                "current_index": 0,
                "use_ir_offset": bool(use_ir_offset),
                "use_mpc": bool(use_mpc),
                "mpc_summary": mpc_summary,
                "offset_pan_deg": off_pan,
                "offset_tilt_deg": off_tilt,
                "elapsed_s": 0.0,
                "points": plan,
                "field": reconstruct_idw_grid([]),
                "error": "",
            }
            self._thread = threading.Thread(
                target=self._run_loop,
                args=(plan, max(100, settle_ms), max(100, ir_wait_ms), segments),
                daemon=True,
                name="thermal-scan-worker",
            )
            self._thread.start()
            return self.get_state()

    def stop_scan(self) -> None:
        self._cancel_evt.set()
        with self._lock:
            self._state["running"] = False

    def get_state(self) -> dict[str, Any]:
        with self._lock:
            return {
                **self._state,
                "points": [dict(p) for p in self._state["points"]],
            }

    def _sleep_interruptible(self, ms: int) -> bool:
        """Returns False if cancelled during wait."""
        deadline = time.monotonic() + ms / 1000.0
        while time.monotonic() < deadline:
            if self._cancel_evt.is_set() or not self._bridge.state.get("armed"):
                return False
            time.sleep(0.05)
        return True

    def _run_loop(
        self,
        plan: list[dict[str, Any]],
        settle_ms: int,
        ir_wait_ms: int,
        segments: list[dict[str, Any]] | None = None,
    ) -> None:
        t0 = time.monotonic()
        prev_pan = float(self._bridge.state.get("pan_deg", 0.0))
        prev_tilt = float(self._bridge.state.get("tilt_deg", 0.0))
        try:
            for i, pt in enumerate(plan):
                if self._cancel_evt.is_set() or not self._bridge.state.get("armed"):
                    break
                with self._lock:
                    self._state["current_index"] = i
                    self._state["elapsed_s"] = round(time.monotonic() - t0, 1)

                used_mpc_seg = False
                if segments is not None and i < len(segments) and segments[i].get("steps"):
                    used_mpc_seg = True
                    steps = segments[i]["steps"]
                    for s in steps[:-1]:
                        if self._cancel_evt.is_set() or not self._bridge.state.get("armed"):
                            break
                        try:
                            self._bridge.aim(float(s["pan_deg"]), float(s["tilt_deg"]))
                        except DeviceCommandError as exc:
                            if "BUSY" in str(exc) or "BUSY" in exc.reply:
                                pass
                            else:
                                raise
                        if not self._sleep_interruptible(int(s.get("dt_ms", 40))):
                            break
                    if self._cancel_evt.is_set() or not self._bridge.state.get("armed"):
                        break

                moved = False
                for _attempt in range(15):
                    if self._cancel_evt.is_set() or not self._bridge.state.get("armed"):
                        break
                    try:
                        self._bridge.goto(pt["pan_deg"], pt["tilt_deg"])
                        moved = True
                        break
                    except DeviceCommandError as exc:
                        if "BUSY" in str(exc) or "BUSY" in exc.reply:
                            if not self._sleep_interruptible(200):
                                break
                            continue
                        raise
                if not moved:
                    break

                if used_mpc_seg:
                    wait_ms = settle_ms + ir_wait_ms
                else:
                    d_max = max(abs(pt["pan_deg"] - prev_pan), abs(pt["tilt_deg"] - prev_tilt))
                    est_move_ms = int((d_max / 45.0) * 1000.0) + 300
                    wait_ms = est_move_ms + settle_ms + ir_wait_ms
                prev_pan = pt["pan_deg"]
                prev_tilt = pt["tilt_deg"]

                if not self._sleep_interruptible(wait_ms):
                    break

                ir = self._bridge.read_ir()
                valid = bool(ir.get("ir_valid")) and ir.get("t_obj_c") is not None
                with self._lock:
                    self._state["points"][i]["t_obj_c"] = ir.get("t_obj_c") if valid else None
                    self._state["points"][i]["t_amb_c"] = ir.get("t_amb_c")
                    self._state["points"][i]["valid"] = valid
                    self._state["done"] = i + 1
                    self._state["elapsed_s"] = round(time.monotonic() - t0, 1)
                    self._state["field"] = reconstruct_idw_grid(self._state["points"])

            if not self._cancel_evt.is_set() and self._bridge.state.get("armed"):
                try:
                    self._bridge.home()
                except Exception:
                    pass
        except Exception as exc:
            with self._lock:
                self._state["error"] = str(exc)
        finally:
            with self._lock:
                self._state["running"] = False
                self._state["current_index"] = -1
                self._state["elapsed_s"] = round(time.monotonic() - t0, 1)
                snapshot = dict(self._state) if self._store is not None and self._state["done"] > 0 else None
            if snapshot is not None:
                try:
                    saved_id = self._store.save_thermal_scan(snapshot, cal_id=self._active_cal_id)
                    with self._lock:
                        self._state["scan_id"] = saved_id
                except Exception:
                    pass

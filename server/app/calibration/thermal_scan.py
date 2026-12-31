"""Thread-safe calibrated infrared thermal scan runner and honest IDW field builder."""
from __future__ import annotations

import math
import threading
import time
from typing import Any

from .mpc_planner import (
    PAN_MAX_DEG,
    PAN_MIN_DEG,
    TILT_MAX_DEG,
    TILT_MIN_DEG,
    default_mpc_config,
    plan_scan_trajectory,
)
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
    support_r: float = 0.28,
    min_neighbors: int = 3,
) -> dict[str, Any]:
    """Regularized IDW over [0,1]x[0,1] workspace with honest coverage gating.

    Cells matching a valid sample are classified as 'measured'.
    Cells with >= min_neighbors valid samples inside support_r are 'interpolated'.
    Cells with 1..(min_neighbors-1) neighbors remain None ('undersampled').
    Cells with 0 neighbors remain None ('uncovered').
    """
    total_cells = grid_w * grid_h
    valid_pts = [p for p in points if p.get("valid") and p.get("t_obj_c") is not None]
    if not valid_pts:
        return {
            "width": grid_w,
            "height": grid_h,
            "grid": [[None for _ in range(grid_w)] for _ in range(grid_h)],
            "support_count": [[0 for _ in range(grid_w)] for _ in range(grid_h)],
            "cell_class": [["uncovered" for _ in range(grid_w)] for _ in range(grid_h)],
            "min_neighbors": int(min_neighbors),
            "support_r": float(support_r),
            "coverage": {
                "measured_cells": 0,
                "interpolated_cells": 0,
                "undersampled_cells": 0,
                "uncovered_cells": total_cells,
                "total_cells": total_cells,
            },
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

    # Deduplicate by distinct spatial location so repeated samples at identical (u, v)
    # cannot artificially inflate support_count / interpolation coverage.
    unique_pts: list[dict[str, Any]] = []
    for p in valid_pts:
        pu, pv, pt_val = float(p["u"]), float(p["v"]), float(p["t_obj_c"])
        matched = None
        for up in unique_pts:
            if math.hypot(pu - up["u"], pv - up["v"]) < 1e-3:
                matched = up
                break
        if matched is not None:
            matched["sum_t"] += pt_val
            matched["count"] += 1
            matched["t_obj_c"] = matched["sum_t"] / matched["count"]
        else:
            unique_pts.append({"u": pu, "v": pv, "t_obj_c": pt_val, "sum_t": pt_val, "count": 1})

    eps2 = eps_u * eps_u
    sr2 = support_r * support_r
    min_n = max(1, int(min_neighbors))
    grid: list[list[float | None]] = []
    support_count: list[list[int]] = []
    cell_class: list[list[str]] = []
    measured_cells = 0
    interpolated_cells = 0
    undersampled_cells = 0
    uncovered_cells = 0

    for gy in range(grid_h):
        v = gy / max(1, grid_h - 1)
        row: list[float | None] = []
        s_row: list[int] = []
        c_row: list[str] = []
        for gx in range(grid_w):
            u = gx / max(1, grid_w - 1)
            w_sum = 0.0
            wt_sum = 0.0
            neighbors = 0
            exact_val: float | None = None
            for p in unique_pts:
                du = u - float(p["u"])
                dv = v - float(p["v"])
                d2 = du * du + dv * dv
                if d2 < 1e-4:
                    exact_val = float(p["t_obj_c"])
                if d2 <= sr2:
                    neighbors += 1
                    w = 1.0 / (d2 + eps2)
                    w_sum += w
                    wt_sum += w * float(p["t_obj_c"])
            s_row.append(neighbors)
            if exact_val is not None:
                row.append(round(exact_val, 2))
                c_row.append("measured")
                measured_cells += 1
            elif neighbors >= min_n and w_sum > 1e-9:
                row.append(round(wt_sum / w_sum, 2))
                c_row.append("interpolated")
                interpolated_cells += 1
            elif neighbors > 0:
                row.append(None)
                c_row.append("undersampled")
                undersampled_cells += 1
            else:
                row.append(None)
                c_row.append("uncovered")
                uncovered_cells += 1
        grid.append(row)
        support_count.append(s_row)
        cell_class.append(c_row)

    return {
        "width": grid_w,
        "height": grid_h,
        "grid": grid,
        "support_count": support_count,
        "cell_class": cell_class,
        "min_neighbors": min_n,
        "support_r": float(support_r),
        "coverage": {
            "measured_cells": measured_cells,
            "interpolated_cells": interpolated_cells,
            "undersampled_cells": undersampled_cells,
            "uncovered_cells": uncovered_cells,
            "total_cells": total_cells,
        },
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


def _check_joint_limits(pan_deg: float, tilt_deg: float) -> bool:
    return (PAN_MIN_DEG <= pan_deg <= PAN_MAX_DEG) and (TILT_MIN_DEG <= tilt_deg <= TILT_MAX_DEG)


class ThermalScanRunner:
    """Runs calibrated serpentine thermal scans on a background thread with isolated job lifecycle."""

    def __init__(self, bridge: GimbalSerialBridge, store: Any = None) -> None:
        self._bridge = bridge
        self._store = store
        self._active_cal_id: int | None = None
        self._lock = threading.RLock()
        self._job_seq = 0
        self._active_job_id = 0
        self._active_cancel_evt: threading.Event | None = None
        self._stopping = False
        self._thread: threading.Thread | None = None
        self._state: dict[str, Any] = {
            "running": False,
            "status": "idle",
            "mode": "IDLE",
            "cal_id": None,
            "total": 0,
            "done": 0,
            "valid_count": 0,
            "current_index": -1,
            "use_ir_offset": True,
            "use_mpc": False,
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
        cal_id: int | None = None,
    ) -> dict[str, Any]:
        with self._lock:
            if self._state["running"] or self._stopping or (self._thread is not None and self._thread.is_alive()):
                raise RuntimeError("上一轮红外扫描仍在运行、停止或落盘中，请稍候再启动。")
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
                    pp = round(p + off_pan, 2)
                    pt_deg = round(t + off_tilt, 2)
                    oob = not _check_joint_limits(pp, pt_deg)
                    plan.append({
                        "point_id": idx + 1,
                        "label": label,
                        "u": u,
                        "v": v,
                        "pan_deg": pp,
                        "tilt_deg": pt_deg,
                        "oob": oob,
                        "status": "out_of_limits" if oob else "pending",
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
                        pp = round(p + off_pan, 2)
                        pt_deg = round(t + off_tilt, 2)
                        oob = not _check_joint_limits(pp, pt_deg)
                        plan.append({
                            "point_id": idx + 1,
                            "row": r,
                            "col": c,
                            "u": round(u, 4),
                            "v": round(v, 4),
                            "pan_deg": pp,
                            "tilt_deg": pt_deg,
                            "oob": oob,
                            "status": "out_of_limits" if oob else "pending",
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

            self._job_seq += 1
            job_id = self._job_seq
            cancel_evt = threading.Event()
            self._active_job_id = job_id
            self._active_cancel_evt = cancel_evt
            self._active_cal_id = cal_id
            self._stopping = False

            self._state = {
                "running": True,
                "status": "running",
                "mode": mode,
                "cal_id": cal_id,
                "total": len(plan),
                "done": 0,
                "valid_count": 0,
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
                args=(job_id, cancel_evt, cal_id, plan, max(100, settle_ms), max(100, ir_wait_ms), segments),
                daemon=True,
                name=f"thermal-scan-{job_id}",
            )
            self._thread.start()
            return self.get_state()

    def stop_scan(self, wait_timeout_s: float = 0.0) -> None:
        with self._lock:
            cancel_evt = self._active_cancel_evt
            th = self._thread
            if cancel_evt is not None:
                cancel_evt.set()
            if th is not None and th.is_alive():
                self._stopping = True
                self._state["status"] = "stopping"
        if wait_timeout_s > 0.0 and th is not None and th.is_alive():
            th.join(timeout=wait_timeout_s)

    def get_state(self) -> dict[str, Any]:
        with self._lock:
            return {
                **self._state,
                "points": [dict(p) for p in self._state["points"]],
            }

    def _is_cancelled(self, job_id: int, cancel_evt: threading.Event) -> bool:
        if cancel_evt.is_set() or not self._bridge.state.get("armed"):
            return True
        with self._lock:
            return self._active_job_id != job_id

    def _sleep_interruptible(self, ms: int, job_id: int, cancel_evt: threading.Event) -> bool:
        """Returns False if cancelled during wait."""
        deadline = time.monotonic() + ms / 1000.0
        while time.monotonic() < deadline:
            if self._is_cancelled(job_id, cancel_evt):
                return False
            time.sleep(0.05)
        return not self._is_cancelled(job_id, cancel_evt)

    def _run_loop(
        self,
        job_id: int,
        cancel_evt: threading.Event,
        cal_id: int | None,
        plan: list[dict[str, Any]],
        settle_ms: int,
        ir_wait_ms: int,
        segments: list[dict[str, Any]] | None = None,
    ) -> None:
        t0 = time.monotonic()
        prev_pan = float(self._bridge.state.get("pan_deg", 0.0))
        prev_tilt = float(self._bridge.state.get("tilt_deg", 0.0))
        last_ir_seq: int | None = None
        aborted_reason = ""
        try:
            # Capture baseline IR sequence BEFORE moving to Point 0 so even the first point
            # must use a strictly newer measurement taken after reaching Point 0.
            try:
                pre_ir = self._bridge.read_ir()
                if pre_ir.get("ir_seq") is not None:
                    last_ir_seq = int(pre_ir["ir_seq"])
            except Exception:
                pass

            for i, pt in enumerate(plan):
                if self._is_cancelled(job_id, cancel_evt):
                    if not cancel_evt.is_set() and not self._bridge.state.get("armed"):
                        aborted_reason = "云台在扫描过程中失去授权（ARM），扫描中止"
                    break
                with self._lock:
                    if self._active_job_id != job_id:
                        break
                    self._state["current_index"] = i
                    self._state["elapsed_s"] = round(time.monotonic() - t0, 1)

                if pt.get("oob"):
                    with self._lock:
                        if self._active_job_id == job_id:
                            self._state["points"][i]["status"] = "out_of_limits"
                            self._state["points"][i]["valid"] = False
                            self._state["done"] = i + 1
                            self._state["elapsed_s"] = round(time.monotonic() - t0, 1)
                    continue

                used_mpc_seg = False
                if segments is not None and i < len(segments) and segments[i].get("steps"):
                    used_mpc_seg = True
                    steps = segments[i]["steps"]
                    for s in steps[:-1]:
                        if self._is_cancelled(job_id, cancel_evt):
                            break
                        try:
                            self._bridge.aim(float(s["pan_deg"]), float(s["tilt_deg"]))
                        except DeviceCommandError as exc:
                            if "BUSY" not in str(exc) and "BUSY" not in exc.reply:
                                raise
                        if not self._sleep_interruptible(int(s.get("dt_ms", 40)), job_id, cancel_evt):
                            break
                    if self._is_cancelled(job_id, cancel_evt):
                        if not cancel_evt.is_set() and not self._bridge.state.get("armed"):
                            aborted_reason = "云台在扫描过程中失去授权（ARM），扫描中止"
                        break

                moved = False
                busy_exhausted = False
                for _attempt in range(15):
                    if self._is_cancelled(job_id, cancel_evt):
                        break
                    try:
                        self._bridge.goto(pt["pan_deg"], pt["tilt_deg"])
                        moved = True
                        break
                    except DeviceCommandError as exc:
                        if "BUSY" in str(exc) or "BUSY" in exc.reply:
                            busy_exhausted = True
                            if not self._sleep_interruptible(200, job_id, cancel_evt):
                                break
                            continue
                        raise
                if not moved or self._is_cancelled(job_id, cancel_evt):
                    if not cancel_evt.is_set():
                        if not self._bridge.state.get("armed"):
                            aborted_reason = "云台在扫描过程中失去授权（ARM），扫描中止"
                        elif busy_exhausted:
                            aborted_reason = f"测点 #{i + 1} 连续 BUSY 超过重试上限，扫描失败"
                        elif not moved:
                            aborted_reason = f"测点 #{i + 1} 云台未能到位，扫描失败"
                    break

                if used_mpc_seg:
                    move_settle_ms = settle_ms
                else:
                    d_max = max(abs(pt["pan_deg"] - prev_pan), abs(pt["tilt_deg"] - prev_tilt))
                    est_move_ms = int((d_max / 45.0) * 1000.0) + 300
                    move_settle_ms = est_move_ms + settle_ms
                prev_pan = pt["pan_deg"]
                prev_tilt = pt["tilt_deg"]

                # Wait for gimbal motion + mechanical settle BEFORE opening the measurement window
                if not self._sleep_interruptible(move_settle_ms, job_id, cancel_evt):
                    if not cancel_evt.is_set() and not self._bridge.state.get("armed"):
                        aborted_reason = "云台在扫描过程中失去授权（ARM），扫描中止"
                    break

                # Open per-point settled measurement window: capture pre-point seq baseline right now
                window_start_mono = time.monotonic()
                pre_pt_seq: int | None = None
                try:
                    pre_pt_ir = self._bridge.read_ir()
                    if pre_pt_ir.get("ir_seq") is not None:
                        pre_pt_seq = int(pre_pt_ir["ir_seq"])
                except Exception:
                    pass
                min_seq_floor: int | None = last_ir_seq
                if pre_pt_seq is not None:
                    min_seq_floor = pre_pt_seq if min_seq_floor is None else max(min_seq_floor, pre_pt_seq)

                if not self._sleep_interruptible(ir_wait_ms, job_id, cancel_evt):
                    if not cancel_evt.is_set() and not self._bridge.state.get("armed"):
                        aborted_reason = "云台在扫描过程中失去授权（ARM），扫描中止"
                    break

                ir = self._bridge.read_ir()
                if self._is_cancelled(job_id, cancel_evt):
                    if not cancel_evt.is_set() and not self._bridge.state.get("armed"):
                        aborted_reason = "云台在扫描过程中失去授权（ARM），扫描中止"
                    break

                window_elapsed_ms = int((time.monotonic() - window_start_mono) * 1000.0)
                max_window_age_ms = min(GimbalSerialBridge.MAX_IR_AGE_MS, max(50, window_elapsed_ms))

                seq = ir.get("ir_seq")
                age_ms = ir.get("ir_age_ms")
                need_retry = (
                    ir.get("confirmed") is True
                    and ir.get("ir_valid") is True
                    and (
                        (seq is not None and min_seq_floor is not None and int(seq) <= min_seq_floor)
                        or (age_ms is not None and int(age_ms) > max_window_age_ms)
                    )
                )
                if need_retry:
                    if not self._sleep_interruptible(600, job_id, cancel_evt):
                        if not cancel_evt.is_set() and not self._bridge.state.get("armed"):
                            aborted_reason = "云台在扫描过程中失去授权（ARM），扫描中止"
                        break
                    ir = self._bridge.read_ir()
                    if self._is_cancelled(job_id, cancel_evt):
                        if not cancel_evt.is_set() and not self._bridge.state.get("armed"):
                            aborted_reason = "云台在扫描过程中失去授权（ARM），扫描中止"
                        break
                    window_elapsed_ms = int((time.monotonic() - window_start_mono) * 1000.0)
                    max_window_age_ms = min(GimbalSerialBridge.MAX_IR_AGE_MS, max(50, window_elapsed_ms))
                    seq = ir.get("ir_seq")
                    age_ms = ir.get("ir_age_ms")

                confirmed = ir.get("confirmed") is True
                ir_status = str(ir.get("ir_status") or ("unconfirmed" if not confirmed else "error"))
                age_ok = (age_ms is not None) and (0 <= int(age_ms) <= max_window_age_ms)
                seq_ok = (seq is not None) and (int(seq) > 0) and (min_seq_floor is None or int(seq) > min_seq_floor)

                valid = (
                    confirmed
                    and ir.get("ir_valid") is True
                    and ir_status == "ok"
                    and age_ok
                    and seq_ok
                    and ir.get("t_obj_c") is not None
                )
                if valid:
                    pt_status = "ok"
                    last_ir_seq = int(seq)
                elif confirmed and ir.get("ir_valid") is True and (not age_ok or not seq_ok):
                    pt_status = "stale_window"
                elif confirmed and seq is None:
                    pt_status = ir_status if ir_status != "ok" else "legacy_unverified"
                else:
                    pt_status = ir_status

                with self._lock:
                    if self._active_job_id != job_id:
                        break
                    target_pt = self._state["points"][i]
                    target_pt["t_obj_c"] = ir.get("t_obj_c") if valid else None
                    target_pt["t_amb_c"] = ir.get("t_amb_c")
                    target_pt["valid"] = valid
                    target_pt["status"] = pt_status
                    target_pt["ir_seq"] = seq
                    target_pt["ir_age_ms"] = age_ms
                    target_pt["actual_pan_deg"] = ir.get("pan_deg")
                    target_pt["actual_tilt_deg"] = ir.get("tilt_deg")
                    self._state["done"] = i + 1
                    self._state["valid_count"] = sum(1 for p in self._state["points"] if p.get("valid"))
                    self._state["elapsed_s"] = round(time.monotonic() - t0, 1)
                    self._state["field"] = reconstruct_idw_grid(self._state["points"])

            if not aborted_reason and not self._is_cancelled(job_id, cancel_evt):
                try:
                    self._bridge.home()
                except Exception:
                    pass
        except Exception as exc:
            aborted_reason = str(exc)
        finally:
            snapshot: dict[str, Any] | None = None
            with self._lock:
                if self._active_job_id == job_id:
                    if aborted_reason:
                        self._state["error"] = aborted_reason
                    valid_count = sum(1 for p in self._state["points"] if p.get("valid"))
                    self._state["valid_count"] = valid_count
                    self._state["elapsed_s"] = round(time.monotonic() - t0, 1)

                    if cancel_evt.is_set():
                        final_status = "cancelled"
                    elif self._state["error"] or self._state["done"] < self._state["total"]:
                        final_status = "failed"
                    elif valid_count == 0:
                        final_status = "failed"
                        self._state["error"] = "所有测点均无有效温度数据"
                    elif valid_count < self._state["total"]:
                        final_status = "partial"
                    else:
                        final_status = "completed"
                    self._state["status"] = final_status

                    if self._state["done"] > 0 and self._store is not None:
                        snapshot = {
                            **self._state,
                            "points": [dict(p) for p in self._state["points"]],
                        }

            saved_id: int | None = None
            persist_err = ""
            if snapshot is not None:
                try:
                    saved_id = self._store.save_thermal_scan(snapshot, cal_id=cal_id)
                except Exception as exc:
                    persist_err = f"热场记录落盘失败：{exc}"

            with self._lock:
                if self._active_job_id == job_id:
                    if saved_id is not None:
                        self._state["scan_id"] = saved_id
                        self._state["persisted"] = True
                        self._state["persist_error"] = ""
                    elif snapshot is not None:
                        self._state["persisted"] = False
                        self._state["persist_error"] = persist_err
                        if persist_err:
                            self._state["error"] = (
                                f"{self._state['error']}；{persist_err}" if self._state["error"] else persist_err
                            )
                            if self._state["status"] != "cancelled":
                                self._state["status"] = "failed"
                    self._state["running"] = False
                    self._state["current_index"] = -1
                    self._state["elapsed_s"] = round(time.monotonic() - t0, 1)
                    self._stopping = False

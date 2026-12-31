"""Thermo_Owl gimbal ground-plane calibration solver (pure numerical model)."""
from __future__ import annotations

import math
from typing import Any

import numpy as np
from scipy.optimize import least_squares, minimize_scalar

# Default SG90 bench parameters matching esp32/laser_scan_demo/laser_scan_demo.ino
DEFAULT_PAN_AXIS: dict[str, int] = {
    "center_us": 1350,
    "min_us": 600,
    "max_us": 2350,
    "min_cdeg": -7500,
    "max_cdeg": 7000,
    "us_per_100deg": 1000,
    "direction": -1,
    "backlash_cdeg": 0,
}

DEFAULT_TILT_AXIS: dict[str, int] = {
    "center_us": 1750,
    "min_us": 500,
    "max_us": 2450,
    "min_cdeg": -7000,
    "max_cdeg": 12500,
    "us_per_100deg": 1000,
    "direction": -1,
    "backlash_cdeg": 0,
}


def predict_angles(
    x_mm: float,
    y_mm: float,
    height_mm: float,
    tilt_ref_deg: float,
    pan_offset_deg: float,
) -> tuple[float, float]:
    """Matches OwlGroundPointToAngles in esp32/laser_scan_demo/ground_scan.c."""
    pan_deg = math.degrees(math.atan2(x_mm, y_mm)) + pan_offset_deg
    r = math.hypot(x_mm, y_mm)
    pitch_down_deg = math.degrees(math.atan2(height_mm, r))
    tilt_deg = tilt_ref_deg - pitch_down_deg
    return pan_deg, tilt_deg


def solve_extrinsics(
    control_points: list[dict[str, Any]],
    init_height_mm: float = 750.0,
    init_tilt_ref_deg: float = 35.0,
    init_pan_offset_deg: float = 0.0,
) -> dict[str, Any]:
    """Fit height_mm, tilt_ref_deg, and pan_offset_deg from >= 4 control points."""
    if len(control_points) < 4:
        raise ValueError("至少需要 4 个标定控制点才能拟合外参。")

    xs = np.array([float(p["x_mm"]) for p in control_points], dtype=float)
    ys = np.array([float(p["y_mm"]) for p in control_points], dtype=float)
    pans = np.array([float(p["pan_deg"]) for p in control_points], dtype=float)
    tilts = np.array([float(p["tilt_deg"]) for p in control_points], dtype=float)

    if np.any(ys <= 0):
        raise ValueError("所有控制点的前方距离 y_mm 必须大于 0。")

    def residuals(params: np.ndarray) -> np.ndarray:
        h, t_ref, p_off = params
        res = []
        for x, y, pan_obs, tilt_obs in zip(xs, ys, pans, tilts):
            pan_pred, tilt_pred = predict_angles(x, y, h, t_ref, p_off)
            res.append(pan_pred - pan_obs)
            res.append(tilt_pred - tilt_obs)
        return np.array(res, dtype=float)

    x0 = np.array([init_height_mm, init_tilt_ref_deg, init_pan_offset_deg], dtype=float)
    bounds = (
        np.array([100.0, -180.0, -45.0], dtype=float),
        np.array([5000.0, 180.0, 45.0], dtype=float),
    )
    sol = least_squares(residuals, x0=x0, bounds=bounds, method="trf")

    h_fit, t_ref_fit, p_off_fit = [float(v) for v in sol.x]
    ang_res = residuals(sol.x)
    ang_rmse_deg = float(np.sqrt(np.mean(ang_res ** 2)))
    ang_max_deg = float(np.max(np.abs(ang_res)))

    x_half_mm = float(max(abs(xs.min()), abs(xs.max())))
    y_near_mm = float(ys.min())
    y_far_mm = float(ys.max())
    if y_far_mm <= y_near_mm:
        y_far_mm = y_near_mm + 100.0

    return {
        "geometry": {
            "height_mm": round(h_fit, 2),
            "tilt_ref_cdeg": round(t_ref_fit * 100.0, 2),
            "pan_offset_cdeg": round(p_off_fit * 100.0, 2),
            "y_near_mm": round(y_near_mm, 2),
            "y_far_mm": round(y_far_mm, 2),
            "x_half_mm": round(x_half_mm, 2),
        },
        "fit_angle_rmse_deg": round(ang_rmse_deg, 4),
        "fit_angle_max_deg": round(ang_max_deg, 4),
        "success": bool(sol.success),
    }


def _require_finite(value: Any, name: str) -> float:
    if isinstance(value, bool) or not isinstance(value, (int, float)):
        raise ValueError(f"{name} 必须为有限数值。")
    num = float(value)
    if not math.isfinite(num):
        raise ValueError(f"{name} 必须为有限数值。")
    return num


def evaluate_validation(
    validation_points: list[dict[str, Any]],
    max_allowed_rmse_mm: float = 35.0,
    max_allowed_err_mm: float = 50.0,
    control_points: list[dict[str, Any]] | None = None,
) -> dict[str, Any]:
    """Compute independent validation RMSE and max error with pass/fail gate."""
    if len(validation_points) < 2:
        raise ValueError("至少需要 2 个独立验证点才能完成验收。")

    cp_coords: list[tuple[float, float]] = []
    if control_points:
        for cp in control_points:
            if isinstance(cp, dict) and "x_mm" in cp and "y_mm" in cp:
                cx = _require_finite(cp["x_mm"], "control_point.x_mm")
                cy = _require_finite(cp["y_mm"], "control_point.y_mm")
                cp_coords.append((cx, cy))

    enriched: list[dict[str, Any]] = []
    errors: list[float] = []
    seen_labels: set[str] = set()
    vp_coords: list[tuple[float, float]] = []

    for idx, pt in enumerate(validation_points):
        if not isinstance(pt, dict):
            raise ValueError(f"validation_points[{idx}] 必须为对象。")
        raw_label = pt.get("label")
        if not isinstance(raw_label, str) or not raw_label.strip():
            raise ValueError(f"validation_points[{idx}].label 必须为非空字符串。")
        norm_label = raw_label.strip().lower()
        if norm_label in seen_labels:
            raise ValueError(f"独立验证点标签重复：{raw_label}")
        seen_labels.add(norm_label)

        x = _require_finite(pt.get("x_mm"), f"validation_points[{idx}].x_mm")
        y = _require_finite(pt.get("y_mm"), f"validation_points[{idx}].y_mm")
        if y <= 0.0:
            raise ValueError(f"validation_points[{idx}].y_mm 必须大于 0。")
        dx = _require_finite(pt.get("measured_dx_mm"), f"validation_points[{idx}].measured_dx_mm")
        dy = _require_finite(pt.get("measured_dy_mm"), f"validation_points[{idx}].measured_dy_mm")

        for j, (ox, oy) in enumerate(vp_coords):
            if math.hypot(x - ox, y - oy) < 50.0:
                raise ValueError(
                    f"独立验证点不能重复或过于接近（[{idx}] 与 [{j}] 间距须 >= 50 mm）。"
                )
        for j, (cx, cy) in enumerate(cp_coords):
            if math.hypot(x - cx, y - cy) < 20.0:
                raise ValueError(
                    f"独立验证点 [{idx}] 不能与标定控制点 [{j}] 重合（间距须 >= 20 mm）。"
                )
        vp_coords.append((x, y))

        err = math.hypot(dx, dy)
        errors.append(err)
        enriched.append(
            {
                "label": raw_label.strip(),
                "x_mm": x,
                "y_mm": y,
                "measured_dx_mm": round(dx, 2),
                "measured_dy_mm": round(dy, 2),
                "error_mm": round(err, 2),
            }
        )

    rmse_mm = float(np.sqrt(np.mean(np.square(errors))))
    max_err_mm = float(np.max(errors))
    passed = (rmse_mm <= max_allowed_rmse_mm) and (max_err_mm <= max_allowed_err_mm)
    return {
        "validation_points": enriched,
        "validation_rmse_mm": round(rmse_mm, 2),
        "validation_max_err_mm": round(max_err_mm, 2),
        "validation_passed": bool(passed),
        "thresholds": {
            "max_rmse_mm": max_allowed_rmse_mm,
            "max_err_mm": max_allowed_err_mm,
        },
    }


def eval_homography(hom: dict[str, Any], u: float, v: float) -> tuple[float, float]:
    """Matches OwlHomographyEval in esp32/laser_scan_demo/ground_scan.c."""
    h = hom["h"]
    tref = float(hom["tref_deg"])
    a = h[0] * u + h[1] * v + h[2]
    b = h[3] * u + h[4] * v + h[5]
    w = h[6] * u + h[7] * v + 1.0
    if w <= 0.05:
        raise ValueError("单应矩阵在目标区域内存在奇异点 (w <= 0.05)。")
    rx = a / w
    ry = b / w
    pan_rad = math.atan(rx)
    tilt_rad = math.atan(ry * math.cos(pan_rad))
    return math.degrees(pan_rad), math.degrees(tilt_rad) + tref


def _dlt_homography_4pt(
    uv_pts: list[tuple[float, float]],
    ang_pts: list[tuple[float, float]],
    tref_deg: float,
) -> list[float] | None:
    A = []
    for (u, v), (pan_deg, tilt_deg) in zip(uv_pts, ang_pts):
        if abs(pan_deg) >= 85.0:
            return None
        tr_deg = tilt_deg - tref_deg
        if tr_deg >= -0.5 or tr_deg <= -88.0:
            return None
        pr = math.radians(pan_deg)
        tr = math.radians(tr_deg)
        rx = math.tan(pr)
        ry = math.tan(tr) / math.cos(pr)
        A.append([u, v, 1.0, 0.0, 0.0, 0.0, -rx * u, -rx * v, -rx])
        A.append([0.0, 0.0, 0.0, u, v, 1.0, -ry * u, -ry * v, -ry])
    _, _, vt = np.linalg.svd(np.array(A, dtype=float))
    H = vt[-1].reshape(3, 3)
    if abs(H[2, 2]) < 1e-12:
        return None
    H = H / H[2, 2]
    h8 = [float(H[0, 0]), float(H[0, 1]), float(H[0, 2]),
          float(H[1, 0]), float(H[1, 1]), float(H[1, 2]),
          float(H[2, 0]), float(H[2, 1])]
    # Verify non-singular across [0,1]^2
    for r in range(5):
        vv = r * 0.25
        for c in range(5):
            uu = c * 0.25
            if h8[6] * uu + h8[7] * vv + 1.0 <= 0.1:
                return None
    return h8


def solve_homography(
    corners: list[dict[str, Any]],
    center_point: dict[str, Any] | None = None,
) -> dict[str, Any]:
    """Solve 3x3 ray-plane homography from 4 clockwise corners (TL, TR, BR, BL) + optional center."""
    if len(corners) != 4:
        raise ValueError("必须提供恰好 4 个顺时针角点（TL, TR, BR, BL）。")

    raw_ang = [(float(c["pan_deg"]), float(c["tilt_deg"])) for c in corners]
    # Check if user recorded near edge first (lower tilt) and far edge second (higher tilt)
    far_tilt_avg = 0.5 * (raw_ang[0][1] + raw_ang[1][1])
    near_tilt_avg = 0.5 * (raw_ang[2][1] + raw_ang[3][1])
    swapped_near_far = far_tilt_avg < near_tilt_avg
    if swapped_near_far:
        # Re-map so TL(0,1)/TR(1,1) are far (higher tilt) and BL(0,0)/BR(1,0) are near (lower tilt)
        # User recorded [0]=NL, [1]=NR, [2]=FR, [3]=FL -> canonical [TL, TR, BR, BL] = [FL, FR, NR, NL]
        canon_ang = [raw_ang[3], raw_ang[2], raw_ang[1], raw_ang[0]]
    else:
        canon_ang = raw_ang

    uv_pts = [(0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)]
    max_tilt = max(t for _, t in canon_ang)
    if center_point is not None and center_point.get("tilt_deg") is not None:
        max_tilt = max(max_tilt, float(center_point["tilt_deg"]))

    lo_tref = max_tilt + 4.0
    hi_tref = max_tilt + 68.0
    center_err_deg: float | None = None

    if center_point is not None and center_point.get("pan_deg") is not None and center_point.get("tilt_deg") is not None:
        cp_pan = float(center_point["pan_deg"])
        cp_tilt = float(center_point["tilt_deg"])

        def obj(tref_val: float) -> float:
            h8 = _dlt_homography_4pt(uv_pts, canon_ang, tref_val)
            if h8 is None:
                return 1e6
            pp, pt = eval_homography({"tref_deg": tref_val, "h": h8}, 0.5, 0.5)
            return (pp - cp_pan) ** 2 + (pt - cp_tilt) ** 2

        opt = minimize_scalar(obj, bounds=(lo_tref, hi_tref), method="bounded")
        best_tref = float(opt.x)
        h8 = _dlt_homography_4pt(uv_pts, canon_ang, best_tref)
        if h8 is None:
            raise ValueError("单应矩阵求解失败：请检查 4 个角点是否顺时针分布且未交叉。")
        pp, pt = eval_homography({"tref_deg": best_tref, "h": h8}, 0.5, 0.5)
        center_err_deg = round(math.hypot(pp - cp_pan, pt - cp_tilt), 3)
    else:
        best_tref = min(max(max_tilt + 20.0, 45.0), hi_tref)
        h8 = _dlt_homography_4pt(uv_pts, canon_ang, best_tref)
        if h8 is None:
            for cand in np.linspace(lo_tref + 2.0, hi_tref - 2.0, 20):
                h8 = _dlt_homography_4pt(uv_pts, canon_ang, float(cand))
                if h8 is not None:
                    best_tref = float(cand)
                    break
        if h8 is None:
            raise ValueError("单应矩阵求解失败：请检查 4 个角点是否顺时针分布且未交叉。")

    hom = {
        "tref_deg": round(best_tref, 4),
        "h": [round(v, 7) for v in h8],
    }

    grid_preview = []
    for r in range(6):
        vv = r / 5.0
        for c in range(6):
            uu = c / 5.0
            pp, pt = eval_homography(hom, uu, vv)
            grid_preview.append({"r": r, "c": c, "u": uu, "v": vv, "pan_deg": round(pp, 2), "tilt_deg": round(pt, 2)})

    edges_mid = {}
    for name, (uu, vv) in [
        ("left_mid", (0.0, 0.5)),
        ("right_mid", (1.0, 0.5)),
        ("near_mid", (0.5, 0.0)),
        ("far_mid", (0.5, 1.0)),
        ("center", (0.5, 0.5)),
    ]:
        pp, pt = eval_homography(hom, uu, vv)
        edges_mid[name] = {"pan_deg": round(pp, 2), "tilt_deg": round(pt, 2)}

    return {
        "homography": hom,
        "swapped_near_far": swapped_near_far,
        "center_err_deg": center_err_deg,
        "edges_mid": edges_mid,
        "grid_preview": grid_preview,
        "used_center_point": center_err_deg is not None,
    }

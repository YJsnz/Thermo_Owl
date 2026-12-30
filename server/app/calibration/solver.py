"""Thermo_Owl gimbal ground-plane calibration solver (pure numerical model)."""
from __future__ import annotations

import math
from typing import Any

import numpy as np
from scipy.optimize import least_squares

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
    "center_us": 800,
    "min_us": 500,
    "max_us": 2450,
    "min_cdeg": -13000,
    "max_cdeg": 3000,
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


def evaluate_validation(
    validation_points: list[dict[str, Any]],
    max_allowed_rmse_mm: float = 35.0,
    max_allowed_err_mm: float = 50.0,
) -> dict[str, Any]:
    """Compute independent validation RMSE and max error with pass/fail gate."""
    if len(validation_points) < 2:
        raise ValueError("至少需要 2 个独立验证点才能完成验收。")

    enriched: list[dict[str, Any]] = []
    errors: list[float] = []
    for pt in validation_points:
        dx = float(pt["measured_dx_mm"])
        dy = float(pt["measured_dy_mm"])
        err = math.hypot(dx, dy)
        errors.append(err)
        enriched.append(
            {
                "label": str(pt["label"]),
                "x_mm": float(pt["x_mm"]),
                "y_mm": float(pt["y_mm"]),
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

"""Zero-dependency strict validator matching contracts/v1/calibration.schema.json (Draft 2020-12)."""
from __future__ import annotations

import math
from typing import Any

from .solver import eval_homography

PAN_MIN_DEG = -75.0
PAN_MAX_DEG = 70.0
TILT_MIN_DEG = -70.0
TILT_MAX_DEG = 125.0
UINT32_MAX = 2**32 - 1

_TOP_KEYS = {
    "schema_version",
    "cal_id",
    "device_id",
    "created_at",
    "clearance_verified",
    "notes",
    "pan",
    "tilt",
    "geometry",
    "control_points",
    "validation_points",
    "validation_rmse_mm",
    "validation_max_err_mm",
    "validation_passed",
}
_TOP_REQUIRED = _TOP_KEYS - {"notes"}

_AXIS_KEYS = {
    "center_us",
    "min_us",
    "max_us",
    "min_cdeg",
    "max_cdeg",
    "us_per_100deg",
    "direction",
    "backlash_cdeg",
}
_GEOM_KEYS = {
    "height_mm",
    "tilt_ref_cdeg",
    "pan_offset_cdeg",
    "y_near_mm",
    "y_far_mm",
    "x_half_mm",
}
_CP_KEYS = {"label", "x_mm", "y_mm", "pan_deg", "tilt_deg"}
_VP_KEYS = {"label", "x_mm", "y_mm", "measured_dx_mm", "measured_dy_mm", "error_mm"}


def _is_int(v: Any) -> bool:
    return isinstance(v, int) and not isinstance(v, bool)


def _is_finite_num(v: Any) -> bool:
    return isinstance(v, (int, float)) and not isinstance(v, bool) and math.isfinite(float(v))


def _check_axis(axis: Any, name: str, errors: list[str]) -> None:
    if not isinstance(axis, dict):
        errors.append(f"{name}: 必须为对象")
        return
    missing = sorted(_AXIS_KEYS - set(axis.keys()))
    extra = sorted(set(axis.keys()) - _AXIS_KEYS)
    if missing:
        errors.append(f"{name}: 缺少字段 {missing}")
    if extra:
        errors.append(f"{name}: 包含未定义字段 {extra}")
    for key in ("center_us", "min_us", "max_us"):
        v = axis.get(key)
        if not _is_int(v) or not (500 <= v <= 2500):
            errors.append(f"{name}.{key}: 必须为 500..2500 的整数")
    if all(_is_int(axis.get(k)) for k in ("min_us", "center_us", "max_us")):
        if not (axis["min_us"] <= axis["center_us"] <= axis["max_us"]):
            errors.append(f"{name}: 必须满足 min_us <= center_us <= max_us")
    for key in ("min_cdeg", "max_cdeg"):
        v = axis.get(key)
        if not _is_int(v) or not (-18000 <= v <= 18000):
            errors.append(f"{name}.{key}: 必须为 -18000..18000 的整数")
    if _is_int(axis.get("min_cdeg")) and _is_int(axis.get("max_cdeg")):
        if not (axis["min_cdeg"] < axis["max_cdeg"]):
            errors.append(f"{name}: 必须满足 min_cdeg < max_cdeg")
    v = axis.get("us_per_100deg")
    if not _is_int(v) or not (200 <= v <= 2500):
        errors.append(f"{name}.us_per_100deg: 必须为 200..2500 的整数")
    v = axis.get("direction")
    if not _is_int(v) or v not in (-1, 1):
        errors.append(f"{name}.direction: 必须为 -1 或 1")
    v = axis.get("backlash_cdeg")
    if not _is_int(v) or not (0 <= v <= 2000):
        errors.append(f"{name}.backlash_cdeg: 必须为 0..2000 的整数")


def validate_geometry(geom: Any) -> list[str]:
    errors: list[str] = []
    if not isinstance(geom, dict):
        return ["geometry: 必须为对象"]
    missing = sorted(_GEOM_KEYS - set(geom.keys()))
    extra = sorted(set(geom.keys()) - _GEOM_KEYS)
    if missing:
        errors.append(f"geometry: 缺少字段 {missing}")
    if extra:
        errors.append(f"geometry: 包含未定义字段 {extra}")
    bounds = {
        "height_mm": (100.0, 5000.0),
        "tilt_ref_cdeg": (-18000.0, 18000.0),
        "pan_offset_cdeg": (-4500.0, 4500.0),
        "y_near_mm": (50.0, 5000.0),
        "y_far_mm": (100.0, 6000.0),
        "x_half_mm": (50.0, 3000.0),
    }
    for key, (lo, hi) in bounds.items():
        if key not in geom:
            continue
        v = geom[key]
        if not _is_finite_num(v) or not (lo <= float(v) <= hi):
            errors.append(f"geometry.{key}: 必须为 {lo}..{hi} 的有限数值")
    if _is_finite_num(geom.get("y_near_mm")) and _is_finite_num(geom.get("y_far_mm")):
        if float(geom["y_far_mm"]) <= float(geom["y_near_mm"]):
            errors.append("geometry: 必须满足 y_far_mm > y_near_mm")
    return errors


def validate_calibration_package(pkg: Any) -> list[str]:
    errors: list[str] = []
    if not isinstance(pkg, dict):
        return ["package: 必须为对象"]
    missing = sorted(_TOP_REQUIRED - set(pkg.keys()))
    extra = sorted(set(pkg.keys()) - _TOP_KEYS)
    if missing:
        errors.append(f"package: 缺少字段 {missing}")
    if extra:
        errors.append(f"package: 包含未定义字段 {extra}")

    if pkg.get("schema_version") != "1.0":
        errors.append("schema_version: 必须为 '1.0'")
    if not _is_int(pkg.get("cal_id")) or not (1 <= pkg["cal_id"] <= UINT32_MAX):
        errors.append("cal_id: 必须为 1..4294967295 的整数")
    dev_id = pkg.get("device_id")
    if not isinstance(dev_id, str) or not (1 <= len(dev_id) <= 64):
        errors.append("device_id: 必须为长度 1..64 的字符串")
    created_at = pkg.get("created_at")
    if not isinstance(created_at, str) or len(created_at.strip()) < 1:
        errors.append("created_at: 必须为非空字符串")
    if not isinstance(pkg.get("clearance_verified"), bool):
        errors.append("clearance_verified: 必须为布尔值")
    if "notes" in pkg and not isinstance(pkg["notes"], str):
        errors.append("notes: 必须为字符串")
    if not isinstance(pkg.get("validation_passed"), bool):
        errors.append("validation_passed: 必须为布尔值")
    for key in ("validation_rmse_mm", "validation_max_err_mm"):
        v = pkg.get(key)
        if not _is_finite_num(v) or float(v) < 0.0:
            errors.append(f"{key}: 必须为 >= 0 的有限数值")

    _check_axis(pkg.get("pan"), "pan", errors)
    _check_axis(pkg.get("tilt"), "tilt", errors)
    errors.extend(validate_geometry(pkg.get("geometry")))

    cps = pkg.get("control_points")
    if not isinstance(cps, list) or len(cps) < 4:
        errors.append("control_points: 至少需要 4 个控制点")
    else:
        seen_labels: set[str] = set()
        coords: list[tuple[float, float]] = []
        for idx, cp in enumerate(cps):
            if not isinstance(cp, dict):
                errors.append(f"control_points[{idx}]: 必须为对象")
                continue
            miss = sorted(_CP_KEYS - set(cp.keys()))
            ext = sorted(set(cp.keys()) - _CP_KEYS)
            if miss:
                errors.append(f"control_points[{idx}]: 缺少字段 {miss}")
            if ext:
                errors.append(f"control_points[{idx}]: 包含未定义字段 {ext}")
            lbl = cp.get("label")
            if not isinstance(lbl, str) or not lbl.strip():
                errors.append(f"control_points[{idx}].label: 必须为非空字符串")
            else:
                norm = lbl.strip().lower()
                if norm in seen_labels:
                    errors.append(f"control_points[{idx}].label: 标签重复 '{lbl}'")
                seen_labels.add(norm)
            if not _is_finite_num(cp.get("x_mm")):
                errors.append(f"control_points[{idx}].x_mm: 必须为有限数值")
            if not _is_finite_num(cp.get("y_mm")) or float(cp["y_mm"]) <= 0.0:
                errors.append(f"control_points[{idx}].y_mm: 必须为 > 0 的有限数值")
            for ak in ("pan_deg", "tilt_deg"):
                av = cp.get(ak)
                if not _is_finite_num(av) or not (-180.0 <= float(av) <= 180.0):
                    errors.append(f"control_points[{idx}].{ak}: 必须为 -180..180 的有限数值")
            if _is_finite_num(cp.get("x_mm")) and _is_finite_num(cp.get("y_mm")):
                x, y = float(cp["x_mm"]), float(cp["y_mm"])
                for j, (ox, oy) in enumerate(coords):
                    if math.hypot(x - ox, y - oy) < 20.0:
                        errors.append(f"control_points[{idx}] 与 [{j}] 位置过于接近或重复（间距须 >= 20 mm）")
                coords.append((x, y))

    vps = pkg.get("validation_points")
    if not isinstance(vps, list) or len(vps) < 2:
        errors.append("validation_points: 至少需要 2 个独立验证点")
    else:
        seen_vp_labels: set[str] = set()
        for idx, vp in enumerate(vps):
            if not isinstance(vp, dict):
                errors.append(f"validation_points[{idx}]: 必须为对象")
                continue
            miss = sorted(_VP_KEYS - set(vp.keys()))
            ext = sorted(set(vp.keys()) - _VP_KEYS)
            if miss:
                errors.append(f"validation_points[{idx}]: 缺少字段 {miss}")
            if ext:
                errors.append(f"validation_points[{idx}]: 包含未定义字段 {ext}")
            lbl = vp.get("label")
            if not isinstance(lbl, str) or not lbl.strip():
                errors.append(f"validation_points[{idx}].label: 必须为非空字符串")
            else:
                norm = lbl.strip().lower()
                if norm in seen_vp_labels:
                    errors.append(f"validation_points[{idx}].label: 标签重复 '{lbl}'")
                seen_vp_labels.add(norm)
            if not _is_finite_num(vp.get("x_mm")):
                errors.append(f"validation_points[{idx}].x_mm: 必须为有限数值")
            if not _is_finite_num(vp.get("y_mm")) or float(vp["y_mm"]) <= 0.0:
                errors.append(f"validation_points[{idx}].y_mm: 必须为 > 0 的有限数值")
            for mk in ("measured_dx_mm", "measured_dy_mm"):
                if not _is_finite_num(vp.get(mk)):
                    errors.append(f"validation_points[{idx}].{mk}: 必须为有限数值")
            if not _is_finite_num(vp.get("error_mm")) or float(vp["error_mm"]) < 0.0:
                errors.append(f"validation_points[{idx}].error_mm: 必须为 >= 0 的有限数值")

    return errors


def validate_homography_payload(hom: Any) -> list[str]:
    errors: list[str] = []
    if not isinstance(hom, dict):
        return ["homography: 必须为对象"]
    tref = hom.get("tref_deg")
    if not _is_finite_num(tref) or not (-180.0 <= float(tref) <= 180.0):
        errors.append("homography.tref_deg: 必须为 -180..180 的有限数值")
    h = hom.get("h")
    if not isinstance(h, list) or len(h) != 8 or not all(_is_finite_num(v) for v in h):
        errors.append("homography.h: 必须为长度为 8 的有限数值数组")
        return errors
    if errors:
        return errors
    norm_hom = {"tref_deg": float(tref), "h": [float(v) for v in h]}
    for r in range(5):
        v = r * 0.25
        for c in range(5):
            u = c * 0.25
            try:
                pan, tilt = eval_homography(norm_hom, u, v)
            except ValueError as exc:
                errors.append(f"homography 网格 ({u},{v}) 求解失败: {exc}")
                return errors
            if not (PAN_MIN_DEG <= pan <= PAN_MAX_DEG) or not (TILT_MIN_DEG <= tilt <= TILT_MAX_DEG):
                errors.append(
                    f"homography 网格 ({u},{v}) 预测角 ({pan:.1f}°, {tilt:.1f}°) 超出云台限位"
                )
                return errors
    return errors


def validate_corners_payload(corners: Any) -> list[str]:
    errors: list[str] = []
    if not isinstance(corners, list) or len(corners) != 4:
        return ["corners: 必须提供恰好 4 个顺时针角点（TL -> TR -> BR -> BL）"]
    for idx, cp in enumerate(corners):
        if not isinstance(cp, dict):
            errors.append(f"corners[{idx}]: 必须为对象")
            continue
        p = cp.get("pan_deg")
        t = cp.get("tilt_deg")
        if not _is_finite_num(p) or not (PAN_MIN_DEG <= float(p) <= PAN_MAX_DEG):
            errors.append(f"corners[{idx}].pan_deg: 必须为 {PAN_MIN_DEG}..{PAN_MAX_DEG} 的有限数值")
        if not _is_finite_num(t) or not (TILT_MIN_DEG <= float(t) <= TILT_MAX_DEG):
            errors.append(f"corners[{idx}].tilt_deg: 必须为 {TILT_MIN_DEG}..{TILT_MAX_DEG} 的有限数值")
    return errors


def verify_homography_matches_control_points(
    hom: dict[str, Any],
    control_points: list[dict[str, Any]],
    tol_deg: float = 0.5,
) -> list[str]:
    """Ensure homography corner predictions match the 4 stored control points (order-independent)."""
    if len(control_points) < 4:
        return ["control_points 少于 4 个，无法校验单应矩阵绑定关系"]
    predicted = []
    for u, v in ((0.0, 1.0), (1.0, 1.0), (1.0, 0.0), (0.0, 0.0)):
        try:
            predicted.append(eval_homography(hom, u, v))
        except ValueError as exc:
            return [f"单应矩阵角点投影失败：{exc}"]
    remaining = [
        (float(cp["pan_deg"]), float(cp["tilt_deg"]))
        for cp in control_points[:4]
        if _is_finite_num(cp.get("pan_deg")) and _is_finite_num(cp.get("tilt_deg"))
    ]
    if len(remaining) != 4:
        return ["control_points 前 4 点角度无效，无法校验单应矩阵绑定关系"]
    for p_pred, t_pred in predicted:
        best_idx = min(
            range(len(remaining)),
            key=lambda i: math.hypot(remaining[i][0] - p_pred, remaining[i][1] - t_pred),
        )
        p_obs, t_obs = remaining.pop(best_idx)
        err = math.hypot(p_obs - p_pred, t_obs - t_pred)
        if err > tol_deg:
            return [f"单应矩阵角点与 control_points 不一致（偏差 {err:.2f}° > {tol_deg:.2f}°）"]
    return []


def homographies_equal(a: dict[str, Any], b: dict[str, Any], tref_tol: float = 1e-4, h_tol: float = 1e-5) -> bool:
    if not isinstance(a, dict) or not isinstance(b, dict):
        return False
    if not _is_finite_num(a.get("tref_deg")) or not _is_finite_num(b.get("tref_deg")):
        return False
    if abs(float(a["tref_deg"]) - float(b["tref_deg"])) > tref_tol:
        return False
    ha, hb = a.get("h"), b.get("h")
    if not isinstance(ha, list) or not isinstance(hb, list) or len(ha) != 8 or len(hb) != 8:
        return False
    return all(
        _is_finite_num(x) and _is_finite_num(y) and abs(float(x) - float(y)) <= h_tol
        for x, y in zip(ha, hb)
    )


def corners_equal(a: list[dict[str, Any]], b: list[dict[str, Any]], tol_deg: float = 1e-4) -> bool:
    if not isinstance(a, list) or not isinstance(b, list) or len(a) != 4 or len(b) != 4:
        return False
    for ca, cb in zip(a, b):
        if not isinstance(ca, dict) or not isinstance(cb, dict):
            return False
        for k in ("pan_deg", "tilt_deg"):
            if not _is_finite_num(ca.get(k)) or not _is_finite_num(cb.get(k)):
                return False
            if abs(float(ca[k]) - float(cb[k])) > tol_deg:
                return False
    return True


def geometries_equal(a: dict[str, Any], b: dict[str, Any], tol: float = 1e-4) -> bool:
    if not isinstance(a, dict) or not isinstance(b, dict):
        return False
    for k in _GEOM_KEYS:
        if not _is_finite_num(a.get(k)) or not _is_finite_num(b.get(k)):
            return False
        if abs(float(a[k]) - float(b[k])) > tol:
            return False
    return True

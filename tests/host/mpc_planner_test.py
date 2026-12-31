"""Unit tests for the pure-Python 2-axis MPC gimbal trajectory planner."""
from __future__ import annotations

import math

from server.app.calibration.mpc_planner import (
    PAN_MAX_DEG,
    PAN_MIN_DEG,
    TILT_MAX_DEG,
    TILT_MIN_DEG,
    default_mpc_config,
    eval_homography_deg,
    plan_scan_trajectory,
    plan_segment_mpc,
)


def _cal7_homography() -> dict:
    return {
        "tref_deg": 37.2402,
        "h": [2.9986142, -0.2809513, -1.3367276, -0.2603875, 1.2012289, -2.0425108, -0.1163592, 2.8295824],
    }


def _build_7x7_waypoints(hom: dict, off_pan: float = 7.0, off_tilt: float = 0.5) -> list[dict]:
    pts = []
    idx = 0
    for r in range(7):
        v = r / 6.0
        c_range = range(7) if (r % 2 == 0) else range(6, -1, -1)
        for c in c_range:
            u = c / 6.0
            p, t = eval_homography_deg(hom, u, v)
            pts.append({
                "point_id": idx + 1,
                "row": r,
                "col": c,
                "u": round(u, 4),
                "v": round(v, 4),
                "pan_deg": round(p + off_pan, 2),
                "tilt_deg": round(t + off_tilt, 2),
            })
            idx += 1
    return pts


def test_mpc_7x7_serpentine_contains_center_and_respects_limits() -> None:
    hom = _cal7_homography()
    wps = _build_7x7_waypoints(hom)
    assert len(wps) == 49
    assert any(abs(p["u"] - 0.5) < 1e-3 and abs(p["v"] - 0.5) < 1e-3 for p in wps)

    # Confirm pitch varies across Row 0 (near edge)
    row0_tilts = [p["tilt_deg"] for p in wps if p["row"] == 0]
    assert max(row0_tilts) - min(row0_tilts) > 10.0

    cfg = default_mpc_config(backlash_pan_deg=0.8, backlash_tilt_deg=0.6)
    plan = plan_scan_trajectory(hom, wps, off_pan=7.0, off_tilt=0.5, start_pan=0.0, start_tilt=0.0, cfg=cfg)
    assert plan["summary"]["total_waypoints"] == 49
    assert plan["summary"]["total_mpc_steps"] > 49

    max_v = float(cfg["max_vel_deg_s"])
    max_a = float(cfg["max_accel_deg_s2"])
    for wp, seg in zip(plan["waypoints"], plan["segments"]):
        assert len(seg["steps"]) >= 4
        for s in seg["steps"]:
            assert PAN_MIN_DEG <= s["pan_deg"] <= PAN_MAX_DEG
            assert TILT_MIN_DEG <= s["tilt_deg"] <= TILT_MAX_DEG
            assert abs(s["v_pan"]) <= max_v + 1e-3
            assert abs(s["v_tilt"]) <= max_v + 1e-3
            assert abs(s["a_pan"]) <= max_a + 1e-3
            assert abs(s["a_tilt"]) <= max_a + 1e-3
        final = seg["steps"][-1]
        assert abs(final["pan_deg"] - wp["pan_deg"]) <= 0.1
        assert abs(final["tilt_deg"] - wp["tilt_deg"]) <= 0.1


def test_mpc_backlash_compensation_on_reversal() -> None:
    hom = _cal7_homography()
    start_pt = {"u": 0.5, "v": 0.5, "pan_deg": 10.0, "tilt_deg": 5.0}
    end_pt = {"u": 0.2, "v": 0.5, "pan_deg": -10.0, "tilt_deg": 5.0}
    seg_no_bl = plan_segment_mpc(hom, start_pt, end_pt, 0.0, 0.0, prev_dir=(1, 0), cfg={"backlash_pan_deg": 0.0, "backlash_tilt_deg": 0.0})
    seg_bl = plan_segment_mpc(hom, start_pt, end_pt, 0.0, 0.0, prev_dir=(1, 0), cfg={"backlash_pan_deg": 1.2, "backlash_tilt_deg": 0.8})
    # Reversing from +1 to -1 shifts intermediate pan slightly more negative
    assert seg_bl["steps"][0]["pan_deg"] <= seg_no_bl["steps"][0]["pan_deg"]
    # Final point still settles cleanly on target
    assert math.isclose(seg_bl["steps"][-1]["pan_deg"], end_pt["pan_deg"], abs_tol=0.05)

"""Pure-Python 2-axis Model Predictive Control (MPC) gimbal trajectory planner.

Generates synchronized Yaw (pan) and Pitch (tilt) trajectories along the
perspective-corrected ground-plane homography with velocity, acceleration, and
joint-limit constraints plus directional SG90 gear backlash pre-compensation.
"""
from __future__ import annotations

import math
from typing import Any

PAN_MIN_DEG = -75.0
PAN_MAX_DEG = 70.0
TILT_MIN_DEG = -70.0
TILT_MAX_DEG = 125.0


def _clamp(val: float, lo: float, hi: float) -> float:
    return lo if val < lo else (hi if val > hi else val)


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


def _min_jerk(tau: float) -> float:
    t = _clamp(tau, 0.0, 1.0)
    return t * t * t * (10.0 + t * (-15.0 + 6.0 * t))


def default_mpc_config(
    backlash_pan_deg: float = 0.8,
    backlash_tilt_deg: float = 0.6,
) -> dict[str, float | int]:
    return {
        "dt_s": 0.04,
        "horizon": 8,
        "max_vel_deg_s": 75.0,
        "max_accel_deg_s2": 280.0,
        "damping": 0.04,
        "q_pos": 18.0,
        "q_vel": 0.35,
        "r_acc": 0.002,
        "r_dacc": 0.008,
        "backlash_pan_deg": float(backlash_pan_deg),
        "backlash_tilt_deg": float(backlash_tilt_deg),
    }


def build_ground_reference(
    homography: dict[str, Any],
    u0: float,
    v0: float,
    u1: float,
    v1: float,
    off_pan: float,
    off_tilt: float,
    n_steps: int,
    dt_s: float = 0.04,
) -> list[tuple[float, float, float, float]]:
    """Build minimum-jerk ground-plane reference [(pan, tilt, v_pan, v_tilt), ...]."""
    n = max(2, int(n_steps))
    pts: list[tuple[float, float]] = []
    for k in range(1, n + 1):
        s = _min_jerk(k / n)
        u = u0 + (u1 - u0) * s
        v = v0 + (v1 - v0) * s
        p_raw, t_raw = eval_homography_deg(homography, u, v)
        p = _clamp(p_raw + off_pan, PAN_MIN_DEG, PAN_MAX_DEG)
        t = _clamp(t_raw + off_tilt, TILT_MIN_DEG, TILT_MAX_DEG)
        pts.append((p, t))

    refs: list[tuple[float, float, float, float]] = []
    inv_dt = 1.0 / max(1e-6, dt_s)
    for k in range(n):
        p, t = pts[k]
        if k == 0:
            p_prev, t_prev = pts[0]
        else:
            p_prev, t_prev = pts[k - 1]
        if k == n - 1:
            vp, vt = 0.0, 0.0
        else:
            vp = (p - p_prev) * inv_dt
            vt = (t - t_prev) * inv_dt
        refs.append((p, t, vp, vt))
    return refs


def _simulate_axis(
    p0: float,
    v0: float,
    accs: list[float],
    dt: float,
    damping: float,
) -> tuple[list[float], list[float]]:
    ps: list[float] = []
    vs: list[float] = []
    p, v = p0, v0
    keep = 1.0 - damping
    half_dt2 = 0.5 * dt * dt
    for a in accs:
        p = p + v * dt + half_dt2 * a
        v = keep * v + a * dt
        ps.append(p)
        vs.append(v)
    return ps, vs


def solve_mpc_axis_step(
    p: float,
    v: float,
    a_prev: float,
    p_ref_h: list[float],
    v_ref_h: list[float],
    dt: float,
    horizon: int,
    p_min: float,
    p_max: float,
    max_vel: float,
    max_accel: float,
    damping: float = 0.04,
    q_pos: float = 18.0,
    q_vel: float = 0.35,
    r_acc: float = 0.002,
    r_dacc: float = 0.008,
    iters: int = 16,
) -> tuple[float, float, float]:
    """Receding-horizon MPC step for one axis using projected coordinate descent."""
    h = max(1, min(horizon, len(p_ref_h), len(v_ref_h)))
    accs = [0.0] * h
    step_lr = 0.18

    def cost(cand: list[float]) -> float:
        ps, vs = _simulate_axis(p, v, cand, dt, damping)
        total = 0.0
        prev_a = a_prev
        for j in range(h):
            ep = ps[j] - p_ref_h[j]
            ev = vs[j] - v_ref_h[j]
            da = cand[j] - prev_a
            total += q_pos * ep * ep + q_vel * ev * ev + r_acc * cand[j] * cand[j] + r_dacc * da * da
            # Soft barrier for position / velocity bounds
            if ps[j] < p_min:
                d = p_min - ps[j]
                total += 400.0 * d * d
            elif ps[j] > p_max:
                d = ps[j] - p_max
                total += 400.0 * d * d
            if abs(vs[j]) > max_vel:
                d = abs(vs[j]) - max_vel
                total += 80.0 * d * d
            prev_a = cand[j]
        return total

    eps = 0.5
    base_cost = cost(accs)
    for _ in range(iters):
        for j in range(h):
            orig = accs[j]
            accs[j] = _clamp(orig + eps, -max_accel, max_accel)
            c_plus = cost(accs)
            accs[j] = _clamp(orig - eps, -max_accel, max_accel)
            c_minus = cost(accs)
            grad = (c_plus - c_minus) / (2.0 * eps)
            cand_a = _clamp(orig - step_lr * grad, -max_accel, max_accel)
            accs[j] = cand_a
            c_new = cost(accs)
            if c_new <= base_cost:
                base_cost = c_new
            else:
                accs[j] = orig
        step_lr *= 0.88

    a0 = _clamp(accs[0], -max_accel, max_accel)
    v_next = _clamp((1.0 - damping) * v + a0 * dt, -max_vel, max_vel)
    p_next = _clamp(p + v * dt + 0.5 * a0 * dt * dt, p_min, p_max)
    return (p_next, v_next, a0)


def _apply_backlash_comp(
    target: float,
    prev: float,
    prev_dir: int,
    backlash_deg: float,
    lo: float,
    hi: float,
) -> tuple[float, int]:
    delta = target - prev
    if abs(delta) < 0.05:
        return (target, prev_dir)
    cur_dir = 1 if delta > 0.0 else -1
    if prev_dir != 0 and cur_dir != prev_dir and backlash_deg > 0.0:
        comp = target + cur_dir * (0.5 * backlash_deg)
        return (_clamp(comp, lo, hi), cur_dir)
    return (target, cur_dir)


def plan_segment_mpc(
    homography: dict[str, Any] | None,
    start_pt: dict[str, float],
    end_pt: dict[str, float],
    off_pan: float,
    off_tilt: float,
    prev_dir: tuple[int, int] = (0, 0),
    cfg: dict[str, float | int] | None = None,
) -> dict[str, Any]:
    """Plan a synchronized 2-axis MPC trajectory segment between two waypoints."""
    c = default_mpc_config()
    if cfg:
        c.update(cfg)

    dt = float(c["dt_s"])
    horizon = int(c["horizon"])
    max_vel = float(c["max_vel_deg_s"])
    max_accel = float(c["max_accel_deg_s2"])
    damping = float(c["damping"])
    q_pos = float(c["q_pos"])
    q_vel = float(c["q_vel"])
    r_acc = float(c["r_acc"])
    r_dacc = float(c["r_dacc"])
    bl_pan = float(c["backlash_pan_deg"])
    bl_tilt = float(c["backlash_tilt_deg"])

    p0 = _clamp(float(start_pt["pan_deg"]), PAN_MIN_DEG, PAN_MAX_DEG)
    t0 = _clamp(float(start_pt["tilt_deg"]), TILT_MIN_DEG, TILT_MAX_DEG)
    p1 = _clamp(float(end_pt["pan_deg"]), PAN_MIN_DEG, PAN_MAX_DEG)
    t1 = _clamp(float(end_pt["tilt_deg"]), TILT_MIN_DEG, TILT_MAX_DEG)

    d_pan = p1 - p0
    d_tilt = t1 - t0
    d_max = max(abs(d_pan), abs(d_tilt))

    # Minimum-jerk peak velocity is 1.875 * distance / duration
    est_dur = (1.875 * d_max) / max(1.0, max_vel) if d_max > 0.1 else 0.16
    n_steps = int(max(4, min(40, math.ceil(est_dur / dt))))

    if (
        homography is not None
        and "u" in start_pt
        and "v" in start_pt
        and "u" in end_pt
        and "v" in end_pt
    ):
        refs = build_ground_reference(
            homography,
            float(start_pt["u"]),
            float(start_pt["v"]),
            float(end_pt["u"]),
            float(end_pt["v"]),
            off_pan,
            off_tilt,
            n_steps,
            dt_s=dt,
        )
    else:
        refs = []
        inv_dt = 1.0 / max(1e-6, dt)
        prev_pr, prev_tr = p0, t0
        for k in range(1, n_steps + 1):
            s = _min_jerk(k / n_steps)
            pr = _clamp(p0 + d_pan * s, PAN_MIN_DEG, PAN_MAX_DEG)
            tr = _clamp(t0 + d_tilt * s, TILT_MIN_DEG, TILT_MAX_DEG)
            if k == n_steps:
                refs.append((pr, tr, 0.0, 0.0))
            else:
                refs.append((pr, tr, (pr - prev_pr) * inv_dt, (tr - prev_tr) * inv_dt))
            prev_pr, prev_tr = pr, tr

    pan_dir, tilt_dir = prev_dir
    p_cur, t_cur = p0, t0
    vp_cur, vt_cur = 0.0, 0.0
    ap_prev, at_prev = 0.0, 0.0
    steps: list[dict[str, float | int]] = []
    max_err = 0.0
    dt_ms = int(round(dt * 1000.0))

    for k in range(n_steps):
        end_h = min(n_steps, k + horizon)
        pr_h = [refs[j][0] for j in range(k, end_h)]
        vpr_h = [refs[j][2] for j in range(k, end_h)]
        tr_h = [refs[j][1] for j in range(k, end_h)]
        vtr_h = [refs[j][3] for j in range(k, end_h)]
        # Pad horizon tail with final target hold
        while len(pr_h) < horizon:
            pr_h.append(p1)
            vpr_h.append(0.0)
            tr_h.append(t1)
            vtr_h.append(0.0)

        p_next, vp_next, ap_next = solve_mpc_axis_step(
            p_cur, vp_cur, ap_prev, pr_h, vpr_h, dt, horizon,
            PAN_MIN_DEG, PAN_MAX_DEG, max_vel, max_accel,
            damping, q_pos, q_vel, r_acc, r_dacc,
        )
        t_next, vt_next, at_next = solve_mpc_axis_step(
            t_cur, vt_cur, at_prev, tr_h, vtr_h, dt, horizon,
            TILT_MIN_DEG, TILT_MAX_DEG, max_vel, max_accel,
            damping, q_pos, q_vel, r_acc, r_dacc,
        )

        ref_p, ref_t = refs[k][0], refs[k][1]
        err = math.hypot(p_next - ref_p, t_next - ref_t)
        if err > max_err:
            max_err = err

        p_out, pan_dir = _apply_backlash_comp(p_next, p_cur, pan_dir, bl_pan, PAN_MIN_DEG, PAN_MAX_DEG)
        t_out, tilt_dir = _apply_backlash_comp(t_next, t_cur, tilt_dir, bl_tilt, TILT_MIN_DEG, TILT_MAX_DEG)

        if k == n_steps - 1:
            p_out, t_out = p1, t1
            vp_next, vt_next = 0.0, 0.0

        steps.append({
            "dt_ms": dt_ms,
            "pan_deg": round(p_out, 2),
            "tilt_deg": round(t_out, 2),
            "v_pan": round(vp_next, 1),
            "v_tilt": round(vt_next, 1),
            "a_pan": round(ap_next, 1),
            "a_tilt": round(at_next, 1),
        })

        p_cur, t_cur = p_next, t_next
        vp_cur, vt_cur = vp_next, vt_next
        ap_prev, at_prev = ap_next, at_next

    return {
        "steps": steps,
        "max_err_deg": round(max_err, 3),
        "duration_s": round(len(steps) * dt, 3),
        "end_dir": (pan_dir, tilt_dir),
    }


def plan_scan_trajectory(
    homography: dict[str, Any],
    waypoints: list[dict[str, Any]],
    off_pan: float,
    off_tilt: float,
    start_pan: float = 0.0,
    start_tilt: float = 0.0,
    cfg: dict[str, float | int] | None = None,
) -> dict[str, Any]:
    """Plan full scan trajectory across all waypoints using coupled 2-axis MPC."""
    c = default_mpc_config()
    if cfg:
        c.update(cfg)

    segments: list[dict[str, Any]] = []
    annotated: list[dict[str, Any]] = []
    cur_pt: dict[str, float] = {"pan_deg": start_pan, "tilt_deg": start_tilt}
    cur_dir = (0, 0)
    total_steps = 0
    total_motion_s = 0.0
    max_track_err = 0.0

    for wp in waypoints:
        seg = plan_segment_mpc(homography, cur_pt, wp, off_pan, off_tilt, prev_dir=cur_dir, cfg=c)
        cur_dir = seg["end_dir"]
        total_steps += len(seg["steps"])
        total_motion_s += float(seg["duration_s"])
        if seg["max_err_deg"] > max_track_err:
            max_track_err = float(seg["max_err_deg"])

        wp_copy = dict(wp)
        wp_copy["dpan_deg"] = round(float(wp["pan_deg"]) - float(cur_pt["pan_deg"]), 2)
        wp_copy["dtilt_deg"] = round(float(wp["tilt_deg"]) - float(cur_pt["tilt_deg"]), 2)
        wp_copy["mpc_steps"] = len(seg["steps"])
        annotated.append(wp_copy)
        segments.append(seg)
        cur_pt = wp

    summary = {
        "total_waypoints": len(annotated),
        "total_mpc_steps": total_steps,
        "est_motion_s": round(total_motion_s, 2),
        "max_tracking_err_deg": round(max_track_err, 3),
        "max_vel_deg_s": float(c["max_vel_deg_s"]),
        "max_accel_deg_s2": float(c["max_accel_deg_s2"]),
        "backlash_pan_deg": float(c["backlash_pan_deg"]),
        "backlash_tilt_deg": float(c["backlash_tilt_deg"]),
    }
    return {
        "waypoints": annotated,
        "segments": segments,
        "summary": summary,
    }

"""End-to-end tests for FastAPI gimbal calibration solver, store, and MOCK bridge."""
from pathlib import Path

from fastapi.testclient import TestClient

from server.app.calibration import router as cal_router
from server.app.calibration.solver import eval_homography, predict_angles, solve_extrinsics, solve_homography
from server.app.calibration.store import CalibrationStore
from server.app.main import app


def test_homography_4_plus_1_eliminates_bulge_and_roll() -> None:
    """Simulated tilted + yaw-offset floor square: 4+1 homography recovers center & midpoints accurately."""
    import math
    # Construct synthetic tilted plane in turret frame (roll=5 deg, pan_off=-6 deg, tref=48 deg, H=820mm)
    true_tref = 48.0
    roll = math.radians(5.0)
    pan_off = -6.0
    H_true = 820.0

    def sim_pt(u: float, v: float) -> tuple[float, float]:
        x = -500.0 + 1000.0 * u
        y = 500.0 + 1000.0 * v
        z = -H_true + x * math.tan(roll)  # rolled floor
        pan = math.degrees(math.atan2(x, y)) + pan_off
        r = math.hypot(x, y)
        tilt = true_tref + math.degrees(math.atan2(z, r))
        return pan, tilt

    corners = []
    for label, (u, v) in [("TL", (0, 1)), ("TR", (1, 1)), ("BR", (1, 0)), ("BL", (0, 0))]:
        p, t = sim_pt(u, v)
        corners.append({"label": label, "pan_deg": p, "tilt_deg": t})
    cp, ct = sim_pt(0.5, 0.5)
    res = solve_homography(corners, center_point={"pan_deg": cp, "tilt_deg": ct})
    assert res["swapped_near_far"] is False
    assert res["used_center_point"] is True
    assert res["center_err_deg"] < 0.05

    # Check left midpoint (u=0, v=0.5) accuracy (linear interp would be off by >8 deg!)
    p_true, t_true = sim_pt(0.0, 0.5)
    p_est, t_est = eval_homography(res["homography"], 0.0, 0.5)
    assert abs(p_est - p_true) < 0.15
    assert abs(t_est - t_true) < 0.15


def test_solver_recovers_ground_extrinsics() -> None:
    true_h, true_tref, true_poff = 780.0, 32.5, -2.0
    corners = [
        ("BL", -500.0, 500.0),
        ("BR", 500.0, 500.0),
        ("TR", 500.0, 1500.0),
        ("TL", -500.0, 1500.0),
    ]
    pts = []
    for label, x, y in corners:
        p, t = predict_angles(x, y, true_h, true_tref, true_poff)
        pts.append({"label": label, "x_mm": x, "y_mm": y, "pan_deg": p, "tilt_deg": t})

    res = solve_extrinsics(pts)
    g = res["geometry"]
    assert res["success"] is True
    assert abs(g["height_mm"] - true_h) < 1.0
    assert abs(g["tilt_ref_cdeg"] / 100.0 - true_tref) < 0.1
    assert abs(g["pan_offset_cdeg"] / 100.0 - true_poff) < 0.1
    assert res["fit_angle_rmse_deg"] < 0.01


def test_api_mock_flow_and_validation_gate(tmp_path: Path) -> None:
    cal_router.store = CalibrationStore(tmp_path / "test_cal.db")
    client = TestClient(app)

    r = client.get("/api/v1/gimbal/ports")
    assert r.status_code == 200
    assert any(p["port"] == "MOCK" for p in r.json()["ports"])

    assert client.post("/api/v1/gimbal/connect", json={"port": "MOCK"}).status_code == 200
    st = client.post("/api/v1/gimbal/init").json()["status"]
    assert st["calibrated"] is True and st["armed"] is True

    st = client.post("/api/v1/gimbal/jog", json={"dpan_deg": 5.0, "dtilt_deg": -3.0}).json()["status"]
    assert st["pan_deg"] == 5.0 and st["tilt_deg"] == -3.0

    # Save failing validation -> must NOT activate
    bad_save = client.post(
        "/api/v1/calibration/save",
        json={
            "geometry": {
                "height_mm": 750.0,
                "tilt_ref_cdeg": 3500.0,
                "pan_offset_cdeg": 0.0,
                "y_near_mm": 500.0,
                "y_far_mm": 1500.0,
                "x_half_mm": 500.0,
            },
            "control_points": [
                {"label": "BL", "x_mm": -500, "y_mm": 500, "pan_deg": -45, "tilt_deg": -11.7},
                {"label": "BR", "x_mm": 500, "y_mm": 500, "pan_deg": 45, "tilt_deg": -11.7},
                {"label": "TR", "x_mm": 500, "y_mm": 1500, "pan_deg": 18.4, "tilt_deg": 9.5},
                {"label": "TL", "x_mm": -500, "y_mm": 1500, "pan_deg": -18.4, "tilt_deg": 9.5},
            ],
            "validation_points": [
                {"label": "VAL1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 80, "measured_dy_mm": 0},
                {"label": "VAL2", "x_mm": 200, "y_mm": 800, "measured_dx_mm": 60, "measured_dy_mm": 0},
            ],
            "activate": True,
        },
    ).json()
    assert bad_save["package"]["validation_passed"] is False
    assert bad_save["is_active"] is False

    # Save passing validation -> must activate
    good_save = client.post(
        "/api/v1/calibration/save",
        json={
            "geometry": {
                "height_mm": 750.0,
                "tilt_ref_cdeg": 3500.0,
                "pan_offset_cdeg": 0.0,
                "y_near_mm": 500.0,
                "y_far_mm": 1500.0,
                "x_half_mm": 500.0,
            },
            "control_points": [
                {"label": "BL", "x_mm": -500, "y_mm": 500, "pan_deg": -45, "tilt_deg": -11.7},
                {"label": "BR", "x_mm": 500, "y_mm": 500, "pan_deg": 45, "tilt_deg": -11.7},
                {"label": "TR", "x_mm": 500, "y_mm": 1500, "pan_deg": 18.4, "tilt_deg": 9.5},
                {"label": "TL", "x_mm": -500, "y_mm": 1500, "pan_deg": -18.4, "tilt_deg": 9.5},
            ],
            "validation_points": [
                {"label": "VAL1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 6, "measured_dy_mm": -4},
                {"label": "VAL2", "x_mm": 200, "y_mm": 800, "measured_dx_mm": -5, "measured_dy_mm": 3},
            ],
            "activate": True,
            "apply_to_device": True,
        },
    ).json()
    assert good_save["package"]["validation_passed"] is True
    assert good_save["is_active"] is True
    assert good_save["applied_to_device"] is True

    # Apply clockwise 4 calibrated corners directly to SQUARE
    ac = client.post(
        "/api/v1/gimbal/apply-corners",
        json={
            "corners": [
                {"label": "TL", "pan_deg": -18.4, "tilt_deg": 9.5},
                {"label": "TR", "pan_deg": 18.4, "tilt_deg": 9.5},
                {"label": "BR", "pan_deg": 45.0, "tilt_deg": -11.7},
                {"label": "BL", "pan_deg": -45.0, "tilt_deg": -11.7},
            ]
        },
    )
    assert ac.status_code == 200 and ac.json()["applied_corners"] == 4

    # Apply homography & test real-time AIM + WebSocket
    hom_res = client.post(
        "/api/v1/calibration/solve-homography",
        json={
            "corners": [
                {"label": "TL", "pan_deg": -21.0, "tilt_deg": 25.0},
                {"label": "TR", "pan_deg": 22.0, "tilt_deg": 29.0},
                {"label": "BR", "pan_deg": 59.0, "tilt_deg": 1.0},
                {"label": "BL", "pan_deg": -61.0, "tilt_deg": -10.0},
            ],
            "center_point": {"pan_deg": 3.7, "tilt_deg": 9.5},
        },
    )
    assert hom_res.status_code == 200
    ah = client.post("/api/v1/gimbal/apply-homography", json={"homography": hom_res.json()["homography"]})
    assert ah.status_code == 200 and ah.json()["mode"] == "homography"

    with client.websocket_connect("/api/v1/ws/gimbal") as ws:
        ws.send_json({"type": "aim", "pan_deg": 12.5, "tilt_deg": -4.0})
        reply = ws.receive_json()
        assert reply["ok"] is True
        assert reply["status"]["pan_deg"] == 12.5 and reply["status"]["tilt_deg"] == -4.0

    # Stop releases torque and disarms; quick demos auto re-arm
    st = client.post("/api/v1/gimbal/stop").json()["status"]
    assert st["armed"] is False and st["pwm"] is False
    assert client.post("/api/v1/gimbal/corners").status_code == 200
    assert client.post("/api/v1/gimbal/start").status_code == 200
    assert client.post("/api/v1/gimbal/home").json()["status"]["armed"] is True
    client.post("/api/v1/gimbal/disconnect")

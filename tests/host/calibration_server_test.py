"""End-to-end tests for FastAPI gimbal calibration solver, store, security guards, and bridge."""
from __future__ import annotations

import collections
import math
from pathlib import Path
import threading
import time

from fastapi.testclient import TestClient
from starlette.websockets import WebSocketDisconnect

from server.app.calibration import router as cal_router
from server.app.calibration.serial_bridge import GimbalSerialBridge
from server.app.calibration.solver import eval_homography, predict_angles, solve_extrinsics, solve_homography
from server.app.calibration.store import CalibrationStore
from server.app.calibration.validator import validate_calibration_package
from server.app.main import app


class FakeSerial:
    """Controllable in-memory serial port to test real serial ack/err/timeout & thread teardown."""

    def __init__(self, handler=None) -> None:
        self.port = ""
        self.baudrate = 115200
        self.timeout = 0.05
        self.dtr = False
        self.rts = False
        self.is_open = False
        self.handler = handler
        self.written: list[str] = []
        self._rx_queue: collections.deque[bytes] = collections.deque()
        self._lock = threading.Lock()

    def open(self) -> None:
        self.is_open = True

    def close(self) -> None:
        self.is_open = False

    def flush(self) -> None:
        return None

    def write(self, data: bytes) -> int:
        text = data.decode("ascii", errors="replace").strip()
        with self._lock:
            self.written.append(text)
        if self.handler is not None:
            reply = self.handler(text)
            if reply is not None:
                with self._lock:
                    self._rx_queue.append((reply + "\n").encode("utf-8"))
        return len(data)

    def read(self, _n: int = 256) -> bytes:
        with self._lock:
            if self._rx_queue:
                return self._rx_queue.popleft()
        time.sleep(0.01)
        return b""


def _valid_geometry() -> dict:
    return {
        "height_mm": 750.0,
        "tilt_ref_cdeg": 3500.0,
        "pan_offset_cdeg": 0.0,
        "y_near_mm": 500.0,
        "y_far_mm": 1500.0,
        "x_half_mm": 500.0,
    }


def _valid_control_points() -> list[dict]:
    return [
        {"label": "BL", "x_mm": -500, "y_mm": 500, "pan_deg": -45, "tilt_deg": -11.7},
        {"label": "BR", "x_mm": 500, "y_mm": 500, "pan_deg": 45, "tilt_deg": -11.7},
        {"label": "TR", "x_mm": 500, "y_mm": 1500, "pan_deg": 18.4, "tilt_deg": 9.5},
        {"label": "TL", "x_mm": -500, "y_mm": 1500, "pan_deg": -18.4, "tilt_deg": 9.5},
    ]


def test_homography_4_plus_1_eliminates_bulge_and_roll() -> None:
    """Simulated tilted + yaw-offset floor square: 4+1 homography recovers center & midpoints accurately."""
    true_tref = 48.0
    roll = math.radians(5.0)
    pan_off = -6.0
    h_true = 820.0

    def sim_pt(u: float, v: float) -> tuple[float, float]:
        x = -500.0 + 1000.0 * u
        y = 500.0 + 1000.0 * v
        z = -h_true + x * math.tan(roll)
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
    cal_router.bridge = GimbalSerialBridge()
    cal_router.store = CalibrationStore(tmp_path / "test_cal.db")
    client = TestClient(app)
    token = cal_router.get_control_token()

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
            "geometry": _valid_geometry(),
            "control_points": _valid_control_points(),
            "validation_points": [
                {"label": "VAL1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 80, "measured_dy_mm": 0},
                {"label": "VAL2", "x_mm": 200, "y_mm": 800, "measured_dx_mm": 60, "measured_dy_mm": 0},
            ],
            "clearance_verified": True,
            "activate": True,
        },
    ).json()
    assert bad_save["package"]["validation_passed"] is False
    assert bad_save["is_active"] is False
    assert bad_save["status"] == "draft"

    # Save passing validation with explicit clearance_verified=True -> activates & confirms device apply
    good_save = client.post(
        "/api/v1/calibration/save",
        json={
            "geometry": _valid_geometry(),
            "control_points": _valid_control_points(),
            "validation_points": [
                {"label": "VAL1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 6, "measured_dy_mm": -4},
                {"label": "VAL2", "x_mm": 200, "y_mm": 800, "measured_dx_mm": -5, "measured_dy_mm": 3},
            ],
            "clearance_verified": True,
            "activate": True,
            "apply_to_device": True,
        },
    ).json()
    assert good_save["package"]["validation_passed"] is True
    assert good_save["is_active"] is True
    assert good_save["applied_to_device"] is True
    assert good_save["device_apply_delivery"] == "confirmed"
    assert validate_calibration_package(good_save["package"]) == []

    ac = client.post(
        "/api/v1/gimbal/apply-corners",
        json={
            "corners": [
                {"label": "TL", "pan_deg": -18.4, "tilt_deg": 9.5},
                {"label": "TR", "pan_deg": 18.4, "tilt_deg": 9.5},
                {"label": "BR", "pan_deg": 45.0, "tilt_deg": -11.7},
                {"label": "BL", "pan_deg": -45.0, "tilt_deg": -11.7},
            ],
            "clearance_verified": True,
            "allow_unverified_preview": True,
        },
    )
    assert ac.status_code == 200 and ac.json()["applied_corners"] == 4
    assert ac.json()["device_confirmed"] is True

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
    ah = client.post(
        "/api/v1/gimbal/apply-homography",
        json={
            "homography": hom_res.json()["homography"],
            "clearance_verified": True,
            "allow_unverified_preview": True,
        },
    )
    assert ah.status_code == 200 and ah.json()["mode"] == "homography"
    assert ah.json()["calibration_state"] == "unverified_preview"

    with client.websocket_connect(f"/api/v1/ws/gimbal?token={token}") as ws:
        ws.send_json({"type": "aim", "pan_deg": 12.5, "tilt_deg": -4.0})
        reply = ws.receive_json()
        assert reply["ok"] is True
        assert reply["status"]["pan_deg"] == 12.5 and reply["status"]["tilt_deg"] == -4.0

    client.post("/api/v1/gimbal/disconnect")


def test_stop_revokes_ws_and_blocks_auto_rearm() -> None:
    """P1-1: STOP latches and revokes stale WS/HTTP inputs; only explicit ARM restores motion."""
    cal_router.bridge = GimbalSerialBridge()
    client = TestClient(app)
    token = cal_router.get_control_token()

    client.post("/api/v1/gimbal/connect", json={"port": "MOCK"})
    client.post("/api/v1/gimbal/init")

    with client.websocket_connect(f"/api/v1/ws/gimbal?token={token}") as ws:
        ws.send_json({"type": "aim", "pan_deg": 10.0, "tilt_deg": -2.0})
        assert ws.receive_json()["ok"] is True

        stop_res = client.post("/api/v1/gimbal/stop").json()
        assert stop_res["stop_requested"] is True
        assert stop_res["device_confirmed"] is True
        assert stop_res["status"]["armed"] is False
        assert stop_res["status"]["pwm"] is False
        assert stop_res["status"]["stop_latched"] is True

        # Stale WS aim MUST be rejected and must NOT auto re-arm
        ws.send_json({"type": "aim", "pan_deg": 15.0, "tilt_deg": -3.0})
        rej = ws.receive_json()
        assert rej["ok"] is False and rej["revoked"] is True
        assert rej["status"]["armed"] is False and rej["status"]["pwm"] is False

        # HTTP motion commands MUST return 409 Conflict instead of auto re-arming
        assert client.post("/api/v1/gimbal/corners").status_code == 409
        assert client.post("/api/v1/gimbal/start").status_code == 409
        assert client.post("/api/v1/gimbal/home").status_code == 409

        # Explicit ARM restores armed state, but OLD WS session stays revoked
        arm_res = client.post("/api/v1/gimbal/arm")
        assert arm_res.status_code == 200
        assert arm_res.json()["status"]["armed"] is True
        assert arm_res.json()["status"]["stop_latched"] is False
        ws.send_json({"type": "aim", "pan_deg": 5.0, "tilt_deg": 0.0})
        assert ws.receive_json()["revoked"] is True

    # New WS after explicit ARM works cleanly
    client.post("/api/v1/gimbal/arm")
    with client.websocket_connect(f"/api/v1/ws/gimbal?token={token}") as ws_new:
        ws_new.send_json({"type": "aim", "pan_deg": 6.0, "tilt_deg": 0.0})
        assert ws_new.receive_json()["ok"] is True

    client.post("/api/v1/gimbal/disconnect")


def test_ws_disconnect_failsafe_stops_and_halts_heartbeat() -> None:
    """P1-2: Disconnecting last WS stops MOCK immediately and sends STOP / halts PING on real serial."""
    # 1) MOCK mode
    cal_router.bridge = GimbalSerialBridge()
    client = TestClient(app)
    token = cal_router.get_control_token()

    client.post("/api/v1/gimbal/connect", json={"port": "MOCK"})
    client.post("/api/v1/gimbal/init")
    with client.websocket_connect(f"/api/v1/ws/gimbal?token={token}") as ws:
        ws.send_json({"type": "aim", "pan_deg": 8.0, "tilt_deg": -1.0})
        assert ws.receive_json()["ok"] is True
    st = client.get("/api/v1/gimbal/status").json()["status"]
    assert st["armed"] is False and st["pwm"] is False and st["stop_latched"] is True
    client.post("/api/v1/gimbal/disconnect")

    # 2) Fake real serial mode: verify STOP is sent on WS disconnect and no PING follows
    fake = FakeSerial(
        handler=lambda cmd: (
            "OK CAL_DEFAULT cal_id=1 armed=0"
            if cmd.startswith("CAL_DEFAULT")
            else f"OK ARM session={cmd.split()[1]}"
            if cmd.startswith("ARM ")
            else "OK STOP pwm=0 armed=0"
            if cmd == "STOP"
            else "OK PONG"
        )
    )
    cal_router.bridge = GimbalSerialBridge(serial_factory=lambda: fake)
    client.post("/api/v1/gimbal/connect", json={"port": "FAKE0"})
    client.post("/api/v1/gimbal/init")
    with client.websocket_connect(f"/api/v1/ws/gimbal?token={token}") as ws:
        ws.send_json({"type": "heartbeat"})
        assert ws.receive_json()["ok"] is True
    assert "STOP" in fake.written
    ping_count_after_close = sum(1 for c in fake.written if c == "PING")
    time.sleep(1.25)
    assert sum(1 for c in fake.written if c == "PING") == ping_count_after_close
    client.post("/api/v1/gimbal/disconnect")


def test_validation_gate_rejects_invalid_schema_duplicate_points_and_default_clearance(tmp_path: Path) -> None:
    """P1-3: Empty geometry/controls, duplicate validation points, or missing clearance cannot activate."""
    cal_router.bridge = GimbalSerialBridge()
    cal_router.store = CalibrationStore(tmp_path / "gate_cal.db")
    client = TestClient(app)

    # Empty geometry & control_points with duplicate zero-error validation points -> 422
    r_bad = client.post(
        "/api/v1/calibration/save",
        json={
            "geometry": {},
            "control_points": [],
            "validation_points": [
                {"label": "V1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 0, "measured_dy_mm": 0},
                {"label": "V1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 0, "measured_dy_mm": 0},
            ],
            "activate": True,
        },
    )
    assert r_bad.status_code == 422

    # Valid package WITHOUT clearance_verified defaults to False -> saved as draft, NOT active
    r_draft = client.post(
        "/api/v1/calibration/save",
        json={
            "geometry": _valid_geometry(),
            "control_points": _valid_control_points(),
            "validation_points": [
                {"label": "V1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 1, "measured_dy_mm": 1},
                {"label": "V2", "x_mm": 250, "y_mm": 800, "measured_dx_mm": -1, "measured_dy_mm": 2},
            ],
            "activate": True,
        },
    )
    assert r_draft.status_code == 200
    assert r_draft.json()["package"]["clearance_verified"] is False
    assert r_draft.json()["is_active"] is False
    assert r_draft.json()["status"] == "draft"
    assert validate_calibration_package(r_draft.json()["package"]) == []

    # Direct apply without clearance_verified -> 422
    r_apply = client.post(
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
    assert r_apply.status_code == 422


def test_real_serial_waits_for_device_ack_and_handles_err_and_timeout() -> None:
    """P1-4: Real serial path only reports success after device OK; ERR -> 409, timeout -> 502."""
    mode = {"behavior": "ok"}

    def handler(cmd: str) -> str | None:
        if cmd.startswith("CAL_DEFAULT"):
            return "OK CAL_DEFAULT cal_id=1 armed=0"
        if cmd.startswith("ARM "):
            return f"OK ARM session={cmd.split()[1]}"
        if cmd == "STOP":
            return "OK STOP pwm=0 armed=0"
        if cmd.startswith("SQHOMOG"):
            if mode["behavior"] == "ok":
                return "OK SQHOMOG mode=homography"
            if mode["behavior"] == "err":
                return "ERR SQHOMOG oob r=0 c=0"
            return None  # timeout
        return "OK"

    fake = FakeSerial(handler=handler)
    cal_router.bridge = GimbalSerialBridge(serial_factory=lambda: fake)
    client = TestClient(app)

    client.post("/api/v1/gimbal/connect", json={"port": "FAKE1"})
    client.post("/api/v1/gimbal/init")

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
    payload = {
        "homography": hom_res.json()["homography"],
        "clearance_verified": True,
        "allow_unverified_preview": True,
    }

    mode["behavior"] = "err"
    r_err = client.post("/api/v1/gimbal/apply-homography", json=payload)
    assert r_err.status_code == 409

    mode["behavior"] = "timeout"
    r_to = client.post("/api/v1/gimbal/apply-homography", json=payload)
    assert r_to.status_code == 502

    mode["behavior"] = "ok"
    r_ok = client.post("/api/v1/gimbal/apply-homography", json=payload)
    assert r_ok.status_code == 200 and r_ok.json()["device_confirmed"] is True

    client.post("/api/v1/gimbal/disconnect")


def test_ws_origin_token_boundary_and_reconnect_thread_lifecycle() -> None:
    """P2: Cross-origin / missing-token WS is rejected; reconnect joins old worker threads."""
    serials: list[FakeSerial] = []

    def make_serial() -> FakeSerial:
        fs = FakeSerial(handler=lambda cmd: "OK STOP pwm=0 armed=0" if cmd == "STOP" else "OK")
        serials.append(fs)
        return fs

    bridge = GimbalSerialBridge(serial_factory=make_serial)
    cal_router.bridge = bridge
    client = TestClient(app)
    token = cal_router.get_control_token()

    # Cross-origin HTTP rejected
    r_origin = client.post("/api/v1/gimbal/stop", headers={"Origin": "https://evil.example"})
    assert r_origin.status_code == 403

    # WS without token rejected (1008)
    try:
        with client.websocket_connect("/api/v1/ws/gimbal"):
            raise AssertionError("Expected WebSocket without token to be rejected")
    except WebSocketDisconnect as exc:
        assert exc.code == 1008

    # WS with bad origin rejected (1008)
    try:
        with client.websocket_connect(
            f"/api/v1/ws/gimbal?token={token}", headers={"Origin": "https://evil.example"}
        ):
            raise AssertionError("Expected cross-origin WebSocket to be rejected")
    except WebSocketDisconnect as exc:
        assert exc.code == 1008

    # Reconnect lifecycle: old threads exit and are joined cleanly
    bridge.connect("FAKE_A")
    hb1, rx1 = bridge._hb_thread, bridge._rx_thread
    assert hb1 is not None and rx1 is not None and hb1.is_alive() and rx1.is_alive()

    bridge.connect("FAKE_B")
    assert not hb1.is_alive() and not rx1.is_alive()
    hb2, rx2 = bridge._hb_thread, bridge._rx_thread
    assert hb2 is not None and rx2 is not None and hb2.is_alive() and rx2.is_alive()

    bridge.disconnect()
    assert not hb2.is_alive() and not rx2.is_alive()
    assert len(serials) == 2

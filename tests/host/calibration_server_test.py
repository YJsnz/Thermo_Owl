"""End-to-end tests for FastAPI gimbal calibration solver, store, security guards, and bridge."""
from __future__ import annotations

import collections
import copy
import json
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


def test_validator_rejects_cal_id_outside_uint32() -> None:
    package = json.loads(
        (Path(__file__).resolve().parents[2] / "contracts" / "v1" / "examples" / "calibration_bench_v1.json").read_text(
            encoding="utf-8"
        )
    )
    assert validate_calibration_package(package) == []

    for value in (0, 4294967296):
        bad = copy.deepcopy(package)
        bad["cal_id"] = value
        errors = validate_calibration_package(bad)
        assert any("cal_id" in error for error in errors), (value, errors)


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

    # While sync_uncertain is active, non-STOP commands are blocked (409) until STOP resyncs.
    mode["behavior"] = "ok"
    r_blocked = client.post("/api/v1/gimbal/apply-homography", json=payload)
    assert r_blocked.status_code == 409

    assert client.post("/api/v1/gimbal/stop").json()["device_confirmed"] is True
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


def test_hung_ws_without_heartbeat_expires_lease_and_stops() -> None:
    """Re-review P1-1: Open/hung WS sending no messages must NOT keep lease alive or PING running."""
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
    cal_router.bridge = GimbalSerialBridge(serial_factory=lambda: fake, client_lease_sec=0.2)
    client = TestClient(app)
    token = cal_router.get_control_token()

    client.post("/api/v1/gimbal/connect", json={"port": "FAKE_HUNG"})
    client.post("/api/v1/gimbal/init")

    with client.websocket_connect(f"/api/v1/ws/gimbal?token={token}"):
        # Deliberately send NO messages while WS stays open
        time.sleep(0.55)
        st = client.get("/api/v1/gimbal/status").json()["status"]
        assert "STOP" in fake.written
        assert st["armed"] is False
        assert st["pwm"] is False
        assert st["stop_latched"] is True
        assert st["last_stop_reason"] == "client_lease_expired"
        pings_after_stop = sum(1 for c in fake.written if c == "PING")
        time.sleep(1.1)
        assert sum(1 for c in fake.written if c == "PING") == pings_after_stop

    client.post("/api/v1/gimbal/disconnect")


def test_late_arm_ack_cannot_clear_stop_latch() -> None:
    """Re-review P1-2: Late OK ARM for a revoked or timed-out session cannot clear STOP latch."""
    drop_next_arm = {"enabled": False}

    def handler(cmd: str) -> str | None:
        if cmd.startswith("CAL_DEFAULT"):
            return "OK CAL_DEFAULT cal_id=1 armed=0"
        if cmd.startswith("ARM "):
            if drop_next_arm["enabled"]:
                return None
            return f"OK ARM session={cmd.split()[1]}"
        if cmd == "STOP":
            return "OK STOP pwm=0 armed=0"
        return "OK PONG"

    fake = FakeSerial(handler=handler)
    bridge = GimbalSerialBridge(serial_factory=lambda: fake)
    cal_router.bridge = bridge
    client = TestClient(app)

    client.post("/api/v1/gimbal/connect", json={"port": "FAKE_LATE"})
    st = client.post("/api/v1/gimbal/init").json()["status"]
    old_sid = st["session"]
    assert st["armed"] is True

    # 1) Confirmed STOP followed by late OK ARM of old session
    stop_res = client.post("/api/v1/gimbal/stop").json()
    assert stop_res["status"]["stop_latched"] is True
    with fake._lock:
        fake._rx_queue.append(f"OK ARM session={old_sid}\n".encode("utf-8"))
    time.sleep(0.1)
    st_after = bridge.get_status()
    assert st_after["armed"] is False
    assert st_after["stop_latched"] is True

    # 2) Timed-out ARM followed by late OK ARM of that timed-out session
    drop_next_arm["enabled"] = True
    r_arm = client.post("/api/v1/gimbal/arm")
    assert r_arm.status_code == 502
    last_arm_cmd = [c for c in fake.written if c.startswith("ARM ")][-1]
    timed_out_sid = int(last_arm_cmd.split()[1])
    with fake._lock:
        fake._rx_queue.append(f"OK ARM session={timed_out_sid}\n".encode("utf-8"))
    time.sleep(0.1)
    st_after2 = bridge.get_status()
    assert st_after2["armed"] is False
    assert st_after2["stop_latched"] is True

    client.post("/api/v1/gimbal/disconnect")


def test_concurrent_status_single_ack_consumed_once_and_stop_preempts() -> None:
    """Re-review P1-3: One STATUS reply satisfies only one waiter; STOP preempts in-flight command."""
    status_count = {"n": 0}
    drop_hang = {"enabled": False}

    def handler(cmd: str) -> str | None:
        if cmd == "STATUS":
            status_count["n"] += 1
            if status_count["n"] == 1:
                return "STATUS mode=IDLE cal=1 armed=0 pwm=0 done=0/36 oob=0 pan=+0.0 tilt=+0.0"
            return None  # Second STATUS gets no reply
        if cmd == "HANG":
            return None if drop_hang["enabled"] else "OK"
        if cmd == "STOP":
            return "OK STOP pwm=0 armed=0"
        return "OK"

    fake = FakeSerial(handler=handler)
    bridge = GimbalSerialBridge(serial_factory=lambda: fake)
    bridge.connect("FAKE_CONC")

    results: list[dict] = []

    def worker() -> None:
        results.append(bridge.send_command_checked("STATUS", ("STATUS ",), timeout_s=0.35))

    t1 = threading.Thread(target=worker)
    t2 = threading.Thread(target=worker)
    t1.start()
    t2.start()
    t1.join(timeout=2.0)
    t2.join(timeout=2.0)

    assert len(results) == 2
    confirmed = [r for r in results if r["confirmed"]]
    timed_out = [r for r in results if r["delivery"] == "timeout"]
    assert len(confirmed) == 1
    assert len(timed_out) == 1
    assert bridge.get_status()["sync_uncertain"] is True

    # Resync with confirmed STOP before issuing the next non-STOP command
    assert bridge.stop(reason="resync_after_timeout", timeout_s=0.5)["device_confirmed"] is True
    assert bridge.get_status()["sync_uncertain"] is False

    # STOP preempts an in-flight timed command without waiting for _cmd_lock
    drop_hang["enabled"] = True
    hang_res: list[dict] = []
    th = threading.Thread(
        target=lambda: hang_res.append(bridge.send_command_checked("HANG", ("OK",), timeout_s=2.0))
    )
    th.start()
    time.sleep(0.08)
    stop_res = bridge.stop(reason="preempt_test", timeout_s=0.5)
    th.join(timeout=1.5)
    assert stop_res["device_confirmed"] is True
    assert len(hang_res) == 1
    assert hang_res[0]["confirmed"] is False
    assert hang_res[0]["delivery"] == "preempted_by_stop"

    bridge.disconnect()


def test_verified_active_cal_id_binds_applied_payload(tmp_path: Path) -> None:
    """Re-review P1-4: Applying with verified_active cal_id rejects tampered payload or missing homography."""
    cal_router.bridge = GimbalSerialBridge()
    cal_router.store = CalibrationStore(tmp_path / "bind_cal.db")
    client = TestClient(app)

    client.post("/api/v1/gimbal/connect", json={"port": "MOCK"})
    client.post("/api/v1/gimbal/init")

    corners = [
        {"label": "TL", "x_mm": -500, "y_mm": 1500, "pan_deg": -21.0, "tilt_deg": 25.0},
        {"label": "TR", "x_mm": 500, "y_mm": 1500, "pan_deg": 22.0, "tilt_deg": 29.0},
        {"label": "BR", "x_mm": 500, "y_mm": 500, "pan_deg": 59.0, "tilt_deg": 1.0},
        {"label": "BL", "x_mm": -500, "y_mm": 500, "pan_deg": -61.0, "tilt_deg": -10.0},
    ]
    hom_res = client.post(
        "/api/v1/calibration/solve-homography",
        json={"corners": corners, "center_point": {"pan_deg": 3.7, "tilt_deg": 9.5}},
    )
    assert hom_res.status_code == 200
    hom1 = hom_res.json()["homography"]

    # Save & activate cal_id #1 WITH bound homography
    s1 = client.post(
        "/api/v1/calibration/save",
        json={
            "geometry": _valid_geometry(),
            "control_points": corners,
            "validation_points": [
                {"label": "VAL1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 4, "measured_dy_mm": -2},
                {"label": "VAL2", "x_mm": 250, "y_mm": 800, "measured_dx_mm": -3, "measured_dy_mm": 2},
            ],
            "homography": hom1,
            "clearance_verified": True,
            "activate": True,
        },
    ).json()
    assert s1["is_active"] is True
    cid1 = s1["cal_id"]

    # Tampered corners / homography / geometry with cal_id #1 MUST be rejected (422)
    tampered_corners = [dict(c, pan_deg=c["pan_deg"] + 1.0) for c in corners]
    assert (
        client.post(
            "/api/v1/gimbal/apply-corners",
            json={"cal_id": cid1, "corners": tampered_corners, "clearance_verified": True},
        ).status_code
        == 422
    )
    tampered_hom = {"tref_deg": hom1["tref_deg"] + 1.0, "h": list(hom1["h"])}
    assert (
        client.post(
            "/api/v1/gimbal/apply-homography",
            json={"cal_id": cid1, "homography": tampered_hom, "clearance_verified": True},
        ).status_code
        == 422
    )
    tampered_geom = dict(_valid_geometry(), height_mm=900.0)
    assert (
        client.post(
            "/api/v1/gimbal/apply-homography",
            json={"cal_id": cid1, "geometry": tampered_geom, "clearance_verified": True},
        ).status_code
        == 422
    )

    # Matching (or omitted) payload with cal_id #1 succeeds as verified_active
    ok_h = client.post(
        "/api/v1/gimbal/apply-homography",
        json={"cal_id": cid1, "clearance_verified": True},
    )
    assert ok_h.status_code == 200
    assert ok_h.json()["calibration_state"] == "verified_active"
    assert ok_h.json()["device_confirmed"] is True

    ok_c = client.post(
        "/api/v1/gimbal/apply-corners",
        json={"cal_id": cid1, "corners": corners, "clearance_verified": True},
    )
    assert ok_c.status_code == 200
    assert ok_c.json()["calibration_state"] == "verified_active"

    # Save & activate cal_id #2 WITHOUT homography -> apply-homography must reject (422)
    s2 = client.post(
        "/api/v1/calibration/save",
        json={
            "geometry": _valid_geometry(),
            "control_points": corners,
            "validation_points": [
                {"label": "VAL1", "x_mm": 0, "y_mm": 1000, "measured_dx_mm": 2, "measured_dy_mm": 1},
                {"label": "VAL2", "x_mm": 250, "y_mm": 800, "measured_dx_mm": -1, "measured_dy_mm": 1},
            ],
            "clearance_verified": True,
            "activate": True,
        },
    ).json()
    assert s2["is_active"] is True
    assert (
        client.post(
            "/api/v1/gimbal/apply-homography",
            json={"cal_id": s2["cal_id"], "clearance_verified": True},
        ).status_code
        == 422
    )

    client.post("/api/v1/gimbal/disconnect")


def test_queued_arm_aborted_before_write_when_stop_occurs() -> None:
    """Re-review P1-1: Queued ARM must NOT be written to serial after STOP confirms."""
    dev = {"armed": False}

    def handler(cmd: str) -> str | None:
        if cmd.startswith("CAL_DEFAULT"):
            return "OK CAL_DEFAULT cal_id=1 armed=0"
        if cmd.startswith("ARM "):
            dev["armed"] = True
            return f"OK ARM session={cmd.split()[1]}"
        if cmd == "STOP":
            dev["armed"] = False
            return "OK STOP pwm=0 armed=0"
        return "OK"

    fake = FakeSerial(handler=handler)
    bridge = GimbalSerialBridge(serial_factory=lambda: fake)
    bridge.connect("FAKE_QUEUE_ARM")
    bridge.init_and_arm()
    assert dev["armed"] is True

    # Hold _cmd_lock to simulate an in-flight command
    bridge._cmd_lock.acquire()
    arm_exc: list[BaseException] = []

    def try_arm() -> None:
        try:
            bridge.arm()
        except BaseException as exc:
            arm_exc.append(exc)

    th = threading.Thread(target=try_arm)
    th.start()
    time.sleep(0.08)

    # STOP confirms while ARM is queued on _cmd_lock
    stop_idx = len(fake.written)
    stop_res = bridge.stop(reason="stop_while_arm_queued", timeout_s=0.5)
    assert stop_res["device_confirmed"] is True
    assert dev["armed"] is False

    # Release _cmd_lock: queued ARM must abort BEFORE writing to serial
    bridge._cmd_lock.release()
    th.join(timeout=1.5)

    assert len(arm_exc) == 1 and isinstance(arm_exc[0], PermissionError)
    written_after_stop = fake.written[stop_idx:]
    assert not any(c.startswith("ARM ") for c in written_after_stop)
    assert dev["armed"] is False
    st = bridge.get_status()
    assert st["armed"] is False and st["stop_latched"] is True

    bridge.disconnect()


def test_timeout_sync_uncertain_blocks_stale_reply_until_stop_resync() -> None:
    """Re-review P1-2: After timeout, sync_uncertain blocks new commands and ignores stale STATUS."""
    mode = {"reply_status": False}

    def handler(cmd: str) -> str | None:
        if cmd == "STATUS":
            if mode["reply_status"]:
                return "STATUS mode=IDLE cal=1 armed=0 pwm=0 done=0/36 oob=0 pan=+0.0 tilt=+0.0"
            return None
        if cmd == "STOP":
            return "OK STOP pwm=0 armed=0"
        return "OK"

    fake = FakeSerial(handler=handler)
    bridge = GimbalSerialBridge(serial_factory=lambda: fake)
    bridge.connect("FAKE_SYNC")

    r1 = bridge.send_command_checked("STATUS", ("STATUS ",), timeout_s=0.15)
    assert r1["delivery"] == "timeout"
    assert bridge.get_status()["sync_uncertain"] is True

    # Inject late STATUS reply from first timed-out command and try a second STATUS
    with fake._lock:
        fake._rx_queue.append(
            b"STATUS mode=IDLE cal=1 armed=1 pwm=1 done=0/36 oob=0 pan=+1.0 tilt=+2.0\n"
        )
    writes_before = len(fake.written)
    r2 = bridge.send_command_checked("STATUS", ("STATUS ",), timeout_s=0.15)
    assert r2["confirmed"] is False
    assert r2["delivery"] == "sync_uncertain"
    assert len(fake.written) == writes_before  # Second STATUS was never written

    time.sleep(0.05)
    # Late STATUS must NOT clear sync_uncertain or flip armed/pwm back to True
    st = bridge.get_status()
    assert st["sync_uncertain"] is True
    assert st["armed"] is False and st["pwm"] is False

    # Confirmed STOP drains stale events and clears sync_uncertain
    stop_res = bridge.stop(reason="resync", timeout_s=0.5)
    assert stop_res["device_confirmed"] is True
    assert bridge.get_status()["sync_uncertain"] is False

    mode["reply_status"] = True
    r3 = bridge.send_command_checked("STATUS", ("STATUS ",), timeout_s=0.5)
    assert r3["confirmed"] is True

    bridge.disconnect()


def test_init_and_arm_aborts_before_arm_when_stop_occurs_mid_transaction() -> None:
    """Re-review P1: STOP between CAL_DEFAULT and ARM aborts the same init_and_arm transaction."""
    dev = {"armed": False}

    def handler(cmd: str) -> str | None:
        if cmd.startswith("CAL_DEFAULT"):
            return "OK CAL_DEFAULT cal_id=1 armed=0"
        if cmd.startswith("ARM "):
            dev["armed"] = True
            return f"OK ARM session={cmd.split()[1]}"
        if cmd == "STOP":
            dev["armed"] = False
            return "OK STOP pwm=0 armed=0"
        return "OK"

    fake = FakeSerial(handler=handler)
    bridge = GimbalSerialBridge(serial_factory=lambda: fake)
    bridge.connect("FAKE_INIT_TX")

    cal_done = threading.Event()
    resume_arm = threading.Event()
    orig_arm = bridge.arm

    def paused_arm(*args, **kwargs):
        cal_done.set()
        assert resume_arm.wait(timeout=2.0)
        return orig_arm(*args, **kwargs)

    bridge.arm = paused_arm  # type: ignore[method-assign]
    init_exc: list[BaseException] = []

    def run_init() -> None:
        try:
            bridge.init_and_arm()
        except BaseException as exc:
            init_exc.append(exc)

    th = threading.Thread(target=run_init)
    th.start()
    assert cal_done.wait(timeout=2.0)

    # STOP confirms between CAL_DEFAULT and ARM
    stop_res = bridge.stop(reason="stop_mid_init", timeout_s=0.5)
    assert stop_res["device_confirmed"] is True
    assert dev["armed"] is False

    # Resume old init_and_arm: ARM MUST NOT be written
    resume_arm.set()
    th.join(timeout=2.0)

    assert len(init_exc) == 1 and isinstance(init_exc[0], PermissionError)
    assert fake.written == ["CAL_DEFAULT VERIFIED", "STOP"]
    assert dev["armed"] is False
    st = bridge.get_status()
    assert st["armed"] is False and st["stop_latched"] is True

    bridge.disconnect()


def test_compound_apply_and_send_raw_respect_stop_boundary() -> None:
    """Re-review P1: Compound apply aborts GEOM after STOP; send_raw cannot bypass STOP or inject lines."""
    drop_status = {"enabled": False}
    orig_stop_cb: dict[str, object] = {"fn": None}

    def handler(cmd: str) -> str | None:
        if cmd.startswith("CAL_DEFAULT"):
            return "OK CAL_DEFAULT cal_id=1 armed=0"
        if cmd.startswith("ARM "):
            return f"OK ARM session={cmd.split()[1]}"
        if cmd == "STOP":
            return "OK STOP pwm=0 armed=0"
        if cmd.startswith("SQHOMOG"):
            fn = orig_stop_cb["fn"]
            if callable(fn):
                fn()
            return "OK SQHOMOG mode=homography"
        if cmd.startswith("GEOM"):
            return "OK GEOM"
        if cmd == "STATUS":
            return None if drop_status["enabled"] else "STATUS mode=IDLE cal=1 armed=0 pwm=0 done=0/36 oob=0 pan=+0.0 tilt=+0.0"
        return "OK"

    fake = FakeSerial(handler=handler)
    bridge = GimbalSerialBridge(serial_factory=lambda: fake)
    cal_router.bridge = bridge
    client = TestClient(app)

    client.post("/api/v1/gimbal/connect", json={"port": "FAKE_RAW"})
    client.post("/api/v1/gimbal/init")

    # 1) Compound apply-homography with geometry: STOP after SQHOMOG prevents GEOM write
    hom = solve_homography(
        [
            {"label": "TL", "pan_deg": -21.0, "tilt_deg": 25.0},
            {"label": "TR", "pan_deg": 22.0, "tilt_deg": 29.0},
            {"label": "BR", "pan_deg": 59.0, "tilt_deg": 1.0},
            {"label": "BL", "pan_deg": -61.0, "tilt_deg": -10.0},
        ],
        center_point={"pan_deg": 3.7, "tilt_deg": 9.5},
    )["homography"]
    orig_stop_cb["fn"] = lambda: bridge.stop(reason="mid_apply", timeout_s=0.5)
    r_apply = client.post(
        "/api/v1/gimbal/apply-homography",
        json={
            "homography": hom,
            "geometry": _valid_geometry(),
            "clearance_verified": True,
            "allow_unverified_preview": True,
        },
    )
    assert r_apply.status_code == 409
    assert not any(c.startswith("GEOM ") for c in fake.written)
    orig_stop_cb["fn"] = None

    # 2) send_raw rejects newline injection, ARM, and motion while stop_latched
    writes_before = len(fake.written)
    try:
        bridge.send_raw("STATUS\nARM 99999")
        raise AssertionError("Expected ValueError for newline injection")
    except ValueError:
        pass
    try:
        bridge.send_raw("ARM 99999")
        raise AssertionError("Expected PermissionError for raw ARM")
    except PermissionError:
        pass
    try:
        bridge.send_raw("HOME")
        raise AssertionError("Expected PermissionError for raw HOME while stopped")
    except PermissionError:
        pass
    assert len(fake.written) == writes_before

    # 3) STOP preempts in-flight send_raw without send_raw stealing OK STOP
    assert bridge.stop(reason="drain_before_raw_test", timeout_s=0.5)["device_confirmed"] is True
    drop_status["enabled"] = True
    raw_out: list[str] = []
    tr = threading.Thread(target=lambda: raw_out.append(bridge.send_raw("STATUS", timeout_s=2.0)))
    tr.start()
    time.sleep(0.08)
    stop_res = bridge.stop(reason="preempt_raw", timeout_s=0.5)
    tr.join(timeout=1.5)
    assert stop_res["device_confirmed"] is True
    assert raw_out == ["ABORTED (preempted_by_stop)"]

    client.post("/api/v1/gimbal/disconnect")

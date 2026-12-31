"""Host regression tests addressing PR #46 review findings (no hardware required)."""
from __future__ import annotations

import collections
from pathlib import Path
import threading
import time

from fastapi.testclient import TestClient
import pytest

from server.app.calibration import router as cal_router
from server.app.calibration.serial_bridge import GimbalSerialBridge
from server.app.calibration.solver import solve_homography
from server.app.calibration.store import CalibrationStore
from server.app.calibration.thermal_scan import ThermalScanRunner, reconstruct_idw_grid
from server.app.main import app


class FakeSerial:
    def __init__(self, handler=None) -> None:
        self.port = ""
        self.baudrate = 115200
        self.timeout = 0.05
        self.dtr = False
        self.rts = False
        self.is_open = False
        self.handler = handler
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


def _sample_homography() -> dict:
    corners = [
        {"label": "TL", "pan_deg": -20.0, "tilt_deg": 25.0},
        {"label": "TR", "pan_deg": 20.0, "tilt_deg": 25.0},
        {"label": "BR", "pan_deg": 45.0, "tilt_deg": -10.0},
        {"label": "BL", "pan_deg": -45.0, "tilt_deg": -10.0},
    ]
    return solve_homography(corners)["homography"]


def test_ir_freshness_error_timeout_and_zero_celsius() -> None:
    replies = iter([
        "OK IR t_obj=26.5 t_amb=22.1 valid=1 amb_valid=1 seq=1 age_ms=10 status=ok offset_pan=+0.00 offset_tilt=+0.00",
        "ERR UNKNOWN",
        None,  # triggers timeout
        "OK IR t_obj=26.5 t_amb=22.1 valid=0 amb_valid=0 seq=1 age_ms=5000 status=stale offset_pan=+0.00 offset_tilt=+0.00",
        "OK IR t_obj=0.0 t_amb=0.0 valid=1 amb_valid=0 seq=2 age_ms=20 status=ok offset_pan=+0.00 offset_tilt=+0.00",
    ])
    def _handler(cmd: str) -> str | None:
        if cmd == "STOP":
            return "OK STOP pwm=0 armed=0"
        return next(replies, None)

    bridge = GimbalSerialBridge(serial_factory=lambda: FakeSerial(_handler))
    try:
        bridge.connect("FAKE0")

        r1 = bridge.read_ir()
        assert r1["confirmed"] is True and r1["ir_valid"] is True
        assert r1["t_obj_c"] == 26.5 and r1["t_amb_c"] == 22.1 and r1["ir_seq"] == 1

        # ERR UNKNOWN must NEVER return cached 26.5C
        r2 = bridge.read_ir()
        assert r2["confirmed"] is False and r2["ir_valid"] is False
        assert r2["t_obj_c"] is None and r2["t_amb_c"] is None

        # Timeout must NEVER return cached 26.5C; clear sync_uncertain via STOP afterwards
        r3 = bridge.read_ir()
        assert r3["confirmed"] is False and r3["ir_valid"] is False
        assert r3["t_obj_c"] is None
        with bridge._lock:
            bridge.state["sync_uncertain"] = False

        # Stale device reply must be marked invalid
        r4 = bridge.read_ir()
        assert r4["confirmed"] is True and r4["ir_valid"] is False
        assert r4["t_obj_c"] is None and r4["t_amb_c"] is None and r4["ir_status"] == "stale"

        # Recovery with legitimate 0.0C object temp and invalid ambient temp
        r5 = bridge.read_ir()
        assert r5["confirmed"] is True and r5["ir_valid"] is True
        assert r5["t_obj_c"] == 0.0 and r5["t_amb_c"] is None and r5["ir_seq"] == 2
    finally:
        bridge.disconnect()


def test_single_point_does_not_create_false_coverage() -> None:
    pts = [{"u": 0.5, "v": 0.5, "pan_deg": 0.0, "tilt_deg": 0.0, "t_obj_c": 25.0, "t_amb_c": 22.0, "valid": True}]
    field = reconstruct_idw_grid(pts)
    non_null = sum(1 for row in field["grid"] for v in row if v is not None)
    assert non_null == 1
    assert field["coverage"]["measured_cells"] == 1
    assert field["coverage"]["interpolated_cells"] == 0

    # A full 7x7 grid populates reliable coverage with >= 3 neighbors
    full_pts = []
    for r in range(7):
        for c in range(7):
            full_pts.append({
                "u": c / 6.0,
                "v": r / 6.0,
                "pan_deg": 0.0,
                "tilt_deg": 0.0,
                "t_obj_c": 20.0 + r * 0.5,
                "t_amb_c": 20.0,
                "valid": True,
            })
    full_field = reconstruct_idw_grid(full_pts)
    assert full_field["coverage"]["measured_cells"] > 0
    assert full_field["coverage"]["interpolated_cells"] > 300


def test_stop_and_restart_isolation_blocks_old_thread_pollution(tmp_path: Path) -> None:
    class BlockingBridge:
        def __init__(self) -> None:
            self.state = {"connected": True, "armed": True, "pan_deg": 0.0, "tilt_deg": 0.0, "ir_offset_pan_deg": 0.0, "ir_offset_tilt_deg": 0.0}
            self.entered_read = threading.Event()
            self.release_read = threading.Event()
            self.call_count = 0

        def goto(self, p: float, t: float) -> dict:
            return {"confirmed": True}

        def home(self) -> dict:
            return {"confirmed": True}

        def read_ir(self) -> dict:
            self.call_count += 1
            if self.call_count in (1, 2):
                # Baseline pre-scan read and per-point pre-window read before Point 0
                return {"confirmed": True, "ir_valid": True, "ir_status": "ok", "ir_age_ms": 10, "t_obj_c": 20.0, "t_amb_c": 20.0, "ir_seq": self.call_count, "pan_deg": 0.0, "tilt_deg": 0.0}
            if self.call_count == 3:
                self.entered_read.set()
                self.release_read.wait(timeout=2.0)
                return {"confirmed": True, "ir_valid": True, "ir_status": "ok", "ir_age_ms": 10, "t_obj_c": 11.0, "t_amb_c": 20.0, "ir_seq": self.call_count, "pan_deg": 0.0, "tilt_deg": 0.0}
            return {"confirmed": True, "ir_valid": True, "ir_status": "ok", "ir_age_ms": 10, "t_obj_c": 28.0, "t_amb_c": 20.0, "ir_seq": self.call_count, "pan_deg": 0.0, "tilt_deg": 0.0}

    store = CalibrationStore(tmp_path / "cal.db")
    bb = BlockingBridge()
    runner = ThermalScanRunner(bb, store=store)  # type: ignore[arg-type]
    hom = _sample_homography()

    runner.start_scan(hom, rows=2, cols=2, use_ir_offset=False, settle_ms=100, ir_wait_ms=100)
    assert bb.entered_read.wait(timeout=3.0)

    # Stop while old thread is blocked in read_ir()
    runner.stop_scan()
    with pytest.raises(RuntimeError):
        runner.start_scan(hom, rows=3, cols=3, use_ir_offset=False, settle_ms=100, ir_wait_ms=100)

    # Release old thread and wait for clean exit
    bb.release_read.set()
    deadline = time.monotonic() + 3.0
    while runner.get_state()["running"] and time.monotonic() < deadline:
        time.sleep(0.05)

    # Now new 3x3 scan must start cleanly with no stale 11.0C value
    st = runner.start_scan(hom, rows=3, cols=3, use_ir_offset=False, settle_ms=100, ir_wait_ms=100)
    assert st["total"] == 9
    assert st["done"] == 0
    assert all(p["t_obj_c"] != 11.0 for p in st["points"])
    runner.stop_scan(wait_timeout_s=3.0)


def test_unconfirmed_ir_offset_not_saved_and_scan_binds_cal_id(tmp_path: Path) -> None:
    orig_store = cal_router.store
    orig_bridge = cal_router.bridge
    orig_runner = cal_router.thermal_runner
    tmp_store = CalibrationStore(tmp_path / "cal_api.db")
    tmp_bridge = GimbalSerialBridge()
    tmp_runner = ThermalScanRunner(tmp_bridge, store=tmp_store)
    cal_router.store = tmp_store
    cal_router.bridge = tmp_bridge
    cal_router.thermal_runner = tmp_runner
    try:
        import re
        client = TestClient(app)
        html = client.get("/").text
        tok = re.search(r'name="thermo-token" content="([^"]+)"', html).group(1)  # type: ignore[union-attr]
        hdr = {"X-Thermo-Token": tok}

        # Connect MOCK (where IROFFSET returns ERR UNKNOWN -> confirmed=False)
        assert client.post("/api/v1/gimbal/connect", json={"port": "MOCK"}, headers=hdr).status_code == 200
        assert client.post("/api/v1/gimbal/init", headers=hdr).status_code == 200

        r_off = client.post("/api/v1/gimbal/ir-offset", json={"dpan_deg": 3.0, "dtilt_deg": 4.0}, headers=hdr)
        assert r_off.status_code == 502
        assert tmp_store.get_ir_offset() is None

        hom = _sample_homography()
        # Reject unverified arbitrary homography without cal_id or preview flag
        r_unv = client.post("/api/v1/thermal-scan/start", json={"homography": hom}, headers=hdr)
        assert r_unv.status_code == 422

        # Save a verified active calibration version
        save_res = client.post(
            "/api/v1/calibration/save",
            json={
                "clearance_verified": True,
                "geometry": {"height_mm": 750, "tilt_ref_cdeg": 3500, "pan_offset_cdeg": 0, "y_near_mm": 500, "y_far_mm": 1500, "x_half_mm": 500},
                "control_points": [
                    {"label": "TL", "x_mm": -500, "y_mm": 1500, "pan_deg": -20.0, "tilt_deg": 25.0},
                    {"label": "TR", "x_mm": 500, "y_mm": 1500, "pan_deg": 20.0, "tilt_deg": 25.0},
                    {"label": "BR", "x_mm": 500, "y_mm": 500, "pan_deg": 45.0, "tilt_deg": -10.0},
                    {"label": "BL", "x_mm": -500, "y_mm": 500, "pan_deg": -45.0, "tilt_deg": -10.0},
                ],
                "validation_points": [
                    {"label": "VAL1", "x_mm": 0.0, "y_mm": 1000.0, "measured_dx_mm": 0.0, "measured_dy_mm": 0.0, "error_mm": 0.0},
                    {"label": "VAL2", "x_mm": 250.0, "y_mm": 800.0, "measured_dx_mm": 0.0, "measured_dy_mm": 0.0, "error_mm": 0.0},
                ],
                "homography": hom,
                "activate": True,
            },
            headers=hdr,
        )
        assert save_res.status_code == 200
        cal_id = save_res.json()["cal_id"]

        # Reject mismatched homography for the verified cal_id
        bad_hom = {"tref_deg": hom["tref_deg"] + 10.0, "h": hom["h"]}
        r_mis = client.post("/api/v1/thermal-scan/start", json={"cal_id": cal_id, "homography": bad_hom}, headers=hdr)
        assert r_mis.status_code == 422

        # Accept verified cal_id and bind it in state
        r_ok = client.post("/api/v1/thermal-scan/start", json={"cal_id": cal_id, "rows": 2, "cols": 2}, headers=hdr)
        assert r_ok.status_code == 200
        assert r_ok.json()["cal_id"] == cal_id
        tmp_runner.stop_scan(wait_timeout_s=3.0)
    finally:
        tmp_runner.stop_scan(wait_timeout_s=2.0)
        tmp_bridge.disconnect()
        cal_router.store = orig_store
        cal_router.bridge = orig_bridge
        cal_router.thermal_runner = orig_runner


def test_legacy_bogus_and_old_age_ir_replies_rejected() -> None:
    replies = iter([
        "OK IR t_obj=25.0 t_amb=20.0 valid=1 offset_pan=+0.00 offset_tilt=+0.00",  # legacy no seq/age/status
        "OK IR t_obj=25.0 t_amb=20.0 valid=1 amb_valid=1 seq=1 age_ms=5000 status=ok offset_pan=+0.00 offset_tilt=+0.00",  # stale age
        "OK IR t_obj=25.0 t_amb=20.0 valid=1 amb_valid=1 seq=2 age_ms=100 status=bogus offset_pan=+0.00 offset_tilt=+0.00",  # unknown status
    ])

    def _handler(cmd: str) -> str | None:
        if cmd == "STOP":
            return "OK STOP pwm=0 armed=0"
        return next(replies, None)

    bridge = GimbalSerialBridge(serial_factory=lambda: FakeSerial(_handler))
    try:
        bridge.connect("FAKE1")
        r_legacy = bridge.read_ir()
        assert r_legacy["confirmed"] is True and r_legacy["ir_valid"] is False
        assert r_legacy["t_obj_c"] is None and r_legacy["ir_status"] == "legacy_unverified"

        r_old = bridge.read_ir()
        assert r_old["confirmed"] is True and r_old["ir_valid"] is False
        assert r_old["t_obj_c"] is None and r_old["ir_status"] == "stale"

        r_bogus = bridge.read_ir()
        assert r_bogus["confirmed"] is True and r_bogus["ir_valid"] is False
        assert r_bogus["t_obj_c"] is None and r_bogus["ir_status"].startswith("invalid_status:")
    finally:
        bridge.disconnect()


def test_duplicate_coordinates_do_not_inflate_coverage() -> None:
    pts = [
        {"u": 0.5, "v": 0.5, "pan_deg": 0.0, "tilt_deg": 0.0, "t_obj_c": 24.0, "t_amb_c": 22.0, "valid": True},
        {"u": 0.5, "v": 0.5, "pan_deg": 0.0, "tilt_deg": 0.0, "t_obj_c": 25.0, "t_amb_c": 22.0, "valid": True},
        {"u": 0.5, "v": 0.5, "pan_deg": 0.0, "tilt_deg": 0.0, "t_obj_c": 26.0, "t_amb_c": 22.0, "valid": True},
    ]
    field = reconstruct_idw_grid(pts)
    non_null = sum(1 for row in field["grid"] for v in row if v is not None)
    assert non_null == 1
    assert field["coverage"]["measured_cells"] == 1
    assert field["coverage"]["interpolated_cells"] == 0


def test_busy_exhaustion_disarm_and_disk_full_report_failed(tmp_path: Path) -> None:
    from server.app.calibration.serial_bridge import DeviceCommandError

    hom = _sample_homography()

    # 1) Continuous ERR BUSY must fail, never report completed
    class BusyBridge:
        state = {"connected": True, "armed": True, "pan_deg": 0.0, "tilt_deg": 0.0, "ir_offset_pan_deg": 0.0, "ir_offset_tilt_deg": 0.0}
        def goto(self, p: float, t: float) -> dict:
            raise DeviceCommandError("ERR BUSY", delivery="rejected", reply="ERR BUSY")
        def home(self) -> dict:
            return {"confirmed": True}
        def read_ir(self) -> dict:
            return {"confirmed": True, "ir_valid": True, "ir_status": "ok", "ir_age_ms": 10, "ir_seq": 1, "t_obj_c": 20.0, "t_amb_c": 20.0, "pan_deg": 0.0, "tilt_deg": 0.0}

    r_busy = ThermalScanRunner(BusyBridge(), store=CalibrationStore(tmp_path / "b.db"))  # type: ignore[arg-type]
    r_busy.start_scan(hom, rows=2, cols=2, use_ir_offset=False, settle_ms=100, ir_wait_ms=100)
    deadline = time.monotonic() + 8.0
    while r_busy.get_state()["running"] and time.monotonic() < deadline:
        time.sleep(0.05)
    st_busy = r_busy.get_state()
    assert st_busy["status"] == "failed"
    assert st_busy["done"] == 0
    assert "BUSY" in st_busy["error"]

    # 2) Disk full on SQLite save must fail explicitly, never silently completed
    class DiskFullStore:
        def save_thermal_scan(self, snapshot: dict, cal_id: int | None = None) -> int:
            raise OSError("disk full")

    class GoodBridge:
        def __init__(self) -> None:
            self.state = {"connected": True, "armed": True, "pan_deg": 0.0, "tilt_deg": 0.0, "ir_offset_pan_deg": 0.0, "ir_offset_tilt_deg": 0.0}
            self.seq = 0
        def goto(self, p: float, t: float) -> dict:
            return {"confirmed": True}
        def home(self) -> dict:
            return {"confirmed": True}
        def read_ir(self) -> dict:
            self.seq += 1
            return {"confirmed": True, "ir_valid": True, "ir_status": "ok", "ir_age_ms": 10, "ir_seq": self.seq, "t_obj_c": 24.5, "t_amb_c": 21.0, "pan_deg": 0.0, "tilt_deg": 0.0}

    r_disk = ThermalScanRunner(GoodBridge(), store=DiskFullStore())  # type: ignore[arg-type]
    r_disk.start_scan(hom, rows=2, cols=2, use_ir_offset=False, settle_ms=100, ir_wait_ms=100)
    deadline = time.monotonic() + 10.0
    while r_disk.get_state()["running"] and time.monotonic() < deadline:
        time.sleep(0.05)
    st_disk = r_disk.get_state()
    assert st_disk["status"] == "failed"
    assert st_disk["persisted"] is False
    assert "disk full" in st_disk["persist_error"]
    assert "disk full" in st_disk["error"]


def test_measurement_window_rejects_pre_settle_samples(tmp_path: Path) -> None:
    """Incrementing seq with age_ms=2999 (> window elapsed) must be rejected on all points."""
    hom = _sample_homography()

    class PreSettleBridge:
        def __init__(self) -> None:
            self.state = {"connected": True, "armed": True, "pan_deg": 0.0, "tilt_deg": 0.0, "ir_offset_pan_deg": 0.0, "ir_offset_tilt_deg": 0.0}
            self.seq = 0
        def goto(self, p: float, t: float) -> dict:
            return {"confirmed": True}
        def home(self) -> dict:
            return {"confirmed": True}
        def read_ir(self) -> dict:
            self.seq += 1
            return {
                "confirmed": True,
                "ir_valid": True,
                "ir_status": "ok",
                "ir_age_ms": 2999,
                "ir_seq": self.seq,
                "t_obj_c": 29.0,
                "t_amb_c": 22.0,
                "pan_deg": 0.0,
                "tilt_deg": 0.0,
            }

    store = CalibrationStore(tmp_path / "win.db")
    runner = ThermalScanRunner(PreSettleBridge(), store=store)  # type: ignore[arg-type]
    runner.start_scan(hom, rows=2, cols=2, use_ir_offset=False, settle_ms=100, ir_wait_ms=100)
    deadline = time.monotonic() + 15.0
    while runner.get_state()["running"] and time.monotonic() < deadline:
        time.sleep(0.05)
    st = runner.get_state()
    assert st["done"] == 4
    assert st["valid_count"] == 0
    assert st["status"] == "failed"
    assert all(not p["valid"] and p["status"] == "stale_window" for p in st["points"])

    hist = store.list_thermal_scans()
    assert len(hist) == 1
    assert hist[0]["status"] == "failed"
    assert hist[0]["valid_count"] == 0
    assert hist[0]["error"] != ""
    replayed = store.get_thermal_scan(hist[0]["scan_id"])
    assert replayed is not None
    assert replayed["status"] == "failed"
    assert replayed["valid_count"] == 0
    assert replayed["error"] != ""


def test_partial_scan_status_persisted_and_replayed(tmp_path: Path) -> None:
    """2 valid + 2 invalid points must end with status='partial' and persist cleanly."""
    hom = _sample_homography()

    class PartialBridge:
        def __init__(self) -> None:
            self.state = {"connected": True, "armed": True, "pan_deg": 0.0, "tilt_deg": 0.0, "ir_offset_pan_deg": 0.0, "ir_offset_tilt_deg": 0.0}
            self.seq = 0
            self.reads = 0
        def goto(self, p: float, t: float) -> dict:
            return {"confirmed": True}
        def home(self) -> dict:
            return {"confirmed": True}
        def read_ir(self) -> dict:
            self.reads += 1
            self.seq += 1
            # Points 2 & 3 (reads after point 1) fail
            if self.reads >= 6:
                return {"confirmed": True, "ir_valid": False, "ir_status": "error", "ir_age_ms": 0, "ir_seq": self.seq, "t_obj_c": None, "t_amb_c": None, "pan_deg": 0.0, "tilt_deg": 0.0}
            return {"confirmed": True, "ir_valid": True, "ir_status": "ok", "ir_age_ms": 20, "ir_seq": self.seq, "t_obj_c": 24.0, "t_amb_c": 21.0, "pan_deg": 0.0, "tilt_deg": 0.0}

    store = CalibrationStore(tmp_path / "part.db")
    runner = ThermalScanRunner(PartialBridge(), store=store)  # type: ignore[arg-type]
    runner.start_scan(hom, rows=2, cols=2, use_ir_offset=False, settle_ms=100, ir_wait_ms=100)
    deadline = time.monotonic() + 15.0
    while runner.get_state()["running"] and time.monotonic() < deadline:
        time.sleep(0.05)
    st = runner.get_state()
    assert st["done"] == 4
    assert st["valid_count"] == 2
    assert st["status"] == "partial"

    replayed = store.get_thermal_scan(st["scan_id"])
    assert replayed is not None
    assert replayed["status"] == "partial"
    assert replayed["valid_count"] == 2


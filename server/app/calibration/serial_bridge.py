"""Thread-safe ESP32 serial bridge with auto-heartbeat and MOCK simulator."""
from __future__ import annotations

import collections
import re
import threading
import time
from typing import Any

try:
    import serial
    from serial.tools import list_ports
except ImportError:  # pragma: no cover
    serial = None
    list_ports = None

from .solver import predict_angles

_OK_ARM_RE = re.compile(r"^OK ARM session=(\d+)$")
_STATUS_RE = re.compile(
    r"STATUS mode=(\S+) cal=(\d+) armed=(\d+) pwm=(\d+) done=(\d+)/(\d+) oob=(\d+) "
    r"pan=([+-]?\d+(?:\.\d+)?) tilt=([+-]?\d+(?:\.\d+)?)"
)


class GimbalSerialBridge:
    """Supervises connection to ESP32 laser_scan_demo (COMx @ 115200) or MOCK mode."""

    def __init__(self) -> None:
        self._lock = threading.RLock()
        self._ser: Any = None
        self._port: str = ""
        self._baud: int = 115200
        self._mock: bool = False
        self._connected: bool = False
        self._session: int = int(time.time())
        self._logs: collections.deque[dict[str, str]] = collections.deque(maxlen=300)
        self._stop_evt = threading.Event()
        self._hb_thread: threading.Thread | None = None
        self._rx_thread: threading.Thread | None = None

        self.state: dict[str, Any] = {
            "connected": False,
            "port": "",
            "mock": False,
            "mode": "IDLE",
            "calibrated": False,
            "armed": False,
            "pwm": False,
            "pan_deg": 0.0,
            "tilt_deg": 0.0,
            "sq_speed": 95,
            "pan_dir": -1,
            "tilt_dir": -1,
            "session": self._session,
        }

    def _log(self, direction: str, text: str) -> None:
        ts = time.strftime("%H:%M:%S")
        self._logs.append({"ts": ts, "dir": direction, "text": text})

    def list_ports(self) -> list[dict[str, str]]:
        ports = [{"port": "MOCK", "description": "内置模拟云台（无硬件体验 / 测试）"}]
        if list_ports is not None:
            for p in list_ports.comports():
                ports.append({"port": p.device, "description": p.description or p.device})
        return ports

    def get_status(self) -> dict[str, Any]:
        with self._lock:
            return dict(self.state)

    def get_logs(self, limit: int = 100) -> list[dict[str, str]]:
        with self._lock:
            items = list(self._logs)
            return items[-limit:]

    def _next_session(self) -> int:
        now_sec = int(time.time())
        if self._session < now_sec:
            self._session = now_sec
        sid = self._session
        self._session += 1
        self.state["session"] = sid
        return sid

    def connect(self, port: str, baud: int = 115200) -> dict[str, Any]:
        self.disconnect()
        with self._lock:
            self._port = port
            self._baud = baud
            self._logs.clear()
            if port.upper() == "MOCK":
                self._mock = True
                self._connected = True
                self.state.update(
                    {
                        "connected": True,
                        "port": "MOCK",
                        "mock": True,
                        "mode": "IDLE",
                        "calibrated": False,
                        "armed": False,
                        "pwm": False,
                        "pan_deg": 0.0,
                        "tilt_deg": 0.0,
                    }
                )
                self._log("SYS", "已连接 MOCK 模拟云台（不操作真实硬件）")
                return dict(self.state)

            if serial is None:
                raise RuntimeError("未安装 pyserial，无法打开真实串口。")

            ser = serial.Serial()
            ser.port = port
            ser.baudrate = baud
            ser.timeout = 0.1
            ser.dtr = False
            ser.rts = False
            ser.open()
            self._ser = ser
            self._mock = False
            self._connected = True
            self.state.update(
                {
                    "connected": True,
                    "port": port,
                    "mock": False,
                    "mode": "IDLE",
                }
            )
            self._stop_evt.clear()
            self._hb_thread = threading.Thread(target=self._heartbeat_loop, daemon=True)
            self._rx_thread = threading.Thread(target=self._rx_loop, daemon=True)
            self._hb_thread.start()
            self._rx_thread.start()
            self._log("SYS", f"已连接 {port} @ {baud}，自动 1.5s PING 保活已开启")
            return dict(self.state)

    def disconnect(self) -> dict[str, Any]:
        with self._lock:
            if not self._connected:
                return dict(self.state)
            self._stop_evt.set()
            if not self._mock and self._ser is not None:
                try:
                    self._ser.write(b"STOP\n")
                    self._ser.flush()
                except Exception:
                    pass
                try:
                    self._ser.close()
                except Exception:
                    pass
            self._ser = None
            self._connected = False
            self._mock = False
            self.state.update(
                {
                    "connected": False,
                    "port": "",
                    "mock": False,
                    "armed": False,
                    "pwm": False,
                    "mode": "IDLE",
                }
            )
            self._log("SYS", "已安全发送 STOP 并断开连接")
            return dict(self.state)

    def _heartbeat_loop(self) -> None:
        while not self._stop_evt.wait(1.5):
            with self._lock:
                if self._connected and not self._mock and self._ser is not None:
                    try:
                        self._ser.write(b"PING\n")
                    except Exception:
                        pass

    def _rx_loop(self) -> None:
        buf = b""
        while not self._stop_evt.is_set():
            ser = self._ser
            if ser is None:
                break
            try:
                data = ser.read(256)
            except Exception:
                break
            if not data:
                continue
            buf += data
            while b"\n" in buf:
                raw_line, buf = buf.split(b"\n", 1)
                line = raw_line.decode("utf-8", errors="replace").strip()
                if not line:
                    continue
                with self._lock:
                    self._parse_line(line)
                    if line != "OK PONG":
                        self._log("RX", line)

    def _parse_line(self, line: str) -> None:
        m_arm = _OK_ARM_RE.match(line)
        if m_arm:
            ack_sid = int(m_arm.group(1))
            if ack_sid >= self._session:
                self._session = ack_sid + 1
            self.state["armed"] = True
            self.state["session"] = ack_sid
            return
        if line.startswith("OK CAL_DEFAULT"):
            self.state["calibrated"] = True
            self.state["armed"] = False
            self.state["pwm"] = False
            return
        if line.startswith("OK STOP") or line.startswith("EVENT LOCAL_BTN_STOP") or line.startswith("FAULT ") or "requires ARM" in line or line.startswith("ERR STOPPED"):
            self.state["mode"] = "IDLE"
            self.state["armed"] = False
            self.state["pwm"] = False
            return
        if line.startswith("OK HOME") or line.startswith("OK GOTO") or line.startswith("OK AIM"):
            self.state["pwm"] = True
            self.state["armed"] = True
            m = re.search(r"pan=([+-]?\d+(?:\.\d+)?)\s+tilt=([+-]?\d+(?:\.\d+)?)", line)
            if m:
                self.state["pan_deg"] = float(m.group(1))
                self.state["tilt_deg"] = float(m.group(2))
            return
        if line.startswith("OK SQUARE"):
            self.state["mode"] = "SQUARE"
            self.state["pwm"] = True
            return
        if line.startswith("SQUARE_DONE"):
            self.state["mode"] = "IDLE"
            if "returning_home=1" in line:
                self.state["pan_deg"] = 0.0
                self.state["tilt_deg"] = 0.0
                self.state["armed"] = True
                self.state["pwm"] = True
            else:
                self.state["armed"] = False
                self.state["pwm"] = False
            return
        if line.startswith("OK SQSPEED"):
            m = re.search(r"deg_s=(\d+)", line)
            if m:
                self.state["sq_speed"] = int(m.group(1))
            return
        m_st = _STATUS_RE.search(line)
        if m_st:
            self.state["mode"] = m_st.group(1)
            self.state["calibrated"] = m_st.group(2) == "1"
            self.state["armed"] = m_st.group(3) == "1"
            self.state["pwm"] = m_st.group(4) == "1"
            self.state["pan_deg"] = float(m_st.group(8))
            self.state["tilt_deg"] = float(m_st.group(9))

    def send_raw(self, cmd: str) -> str:
        cmd = cmd.strip()
        if not cmd:
            return ""
        with self._lock:
            if not self._connected:
                raise RuntimeError("尚未连接云台串口。")
            self._log("TX", cmd)
            if self._mock:
                reply = self._handle_mock(cmd)
                self._parse_line(reply)
                self._log("RX", reply)
                return reply
            assert self._ser is not None
            self._ser.write((cmd + "\n").encode("ascii"))
            self._ser.flush()
            return "SENT"

    def _handle_mock(self, cmd: str) -> str:
        parts = cmd.split()
        op = parts[0].upper()
        if op == "PING":
            return "OK PONG"
        if op == "STOP":
            return "OK STOP pwm=0 armed=0 (laser_power=external_manual)"
        if op == "CAL_DEFAULT" and len(parts) == 2 and parts[1].upper() == "VERIFIED":
            return "OK CAL_DEFAULT cal_id=1 armed=0 pan_dir=-1 tilt_dir=-1 watchdog_ms=5000"
        if op == "ARM" and len(parts) == 2:
            return f"OK ARM session={int(parts[1])}"
        if op == "HOME":
            if not self.state["armed"]:
                return "ERR GOTO requires ARM <session_id>"
            return "OK HOME pan=+0.0 tilt=+0.0 (hold until STOP/watchdog)"
        if op == "GOTO" and len(parts) == 3:
            if not self.state["armed"]:
                return "ERR GOTO requires ARM <session_id>"
            p = max(-75.0, min(70.0, float(parts[1])))
            t = max(-130.0, min(30.0, float(parts[2])))
            return f"OK GOTO pan={p:+.1f} tilt={t:+.1f} (hold until STOP/watchdog)"
        if op == "SQSPEED" and len(parts) == 2:
            spd = max(20, min(120, int(parts[1])))
            return f"OK SQSPEED deg_s={spd} (trap cruise)"
        if op == "AIM" and len(parts) == 3:
            if not self.state["armed"]:
                return "ERR AIM requires ARM <session_id>"
            p = max(-75.0, min(70.0, float(parts[1])))
            t = max(-130.0, min(30.0, float(parts[2])))
            return f"OK AIM pan={p:+.1f} tilt={t:+.1f}"
        if op == "SQHOMOG":
            if len(parts) == 2 and parts[1].upper() == "CLEAR":
                return "OK SQHOMOG mode=geom"
            if len(parts) == 10:
                return "OK SQHOMOG mode=homography"
            return "ERR SQHOMOG requires tref + 8 params or CLEAR"
        if op == "SQCORNERS":
            if len(parts) == 2 and parts[1].upper() == "CLEAR":
                return "OK SQCORNERS mode=geom"
            if len(parts) == 9:
                return "OK SQCORNERS mode=custom_4pt"
            return "ERR SQCORNERS requires 8 angles or CLEAR"
        if op == "SQUARE":
            if not self.state["armed"]:
                return "ERR SQUARE requires ARM <session_id>"
            laps = int(parts[1]) if len(parts) == 2 else 1
            return f"OK SQUARE laps={laps} speed={self.state['sq_speed']}deg/s dwell_ms=250"
        if op == "START":
            if not self.state["armed"]:
                return "ERR START requires ARM <session_id>"
            return "OK START total=36 reachable=36 oob=0"
        if op == "CORNERS":
            if not self.state["armed"]:
                return "ERR START requires ARM <session_id>"
            return "OK CORNERS total=5 reachable=5 oob=0"
        if op == "GEOM" and len(parts) == 8:
            return "OK GEOM"
        if op == "STATUS":
            return (
                f"STATUS mode={self.state['mode']} cal={int(self.state['calibrated'])} "
                f"armed={int(self.state['armed'])} pwm={int(self.state['pwm'])} "
                f"done=0/36 oob=0 pan={self.state['pan_deg']:+.1f} tilt={self.state['tilt_deg']:+.1f}"
            )
        return "ERR UNKNOWN"

    def init_and_arm(self) -> dict[str, Any]:
        if not self._mock:
            with self._lock:
                self.state["calibrated"] = False
                self.state["armed"] = False
        self.send_raw("CAL_DEFAULT VERIFIED")
        if not self._mock:
            deadline = time.monotonic() + 1.5
            while time.monotonic() < deadline:
                with self._lock:
                    if self.state["calibrated"]:
                        break
                time.sleep(0.05)
        sid = self._next_session()
        self.send_raw(f"ARM {sid}")
        if not self._mock:
            deadline = time.monotonic() + 0.8
            while time.monotonic() < deadline:
                with self._lock:
                    if self.state["armed"]:
                        break
                time.sleep(0.05)
        return self.get_status()

    def ensure_armed(self) -> None:
        with self._lock:
            need = self._connected and self.state["calibrated"] and not self.state["armed"]
        if need:
            sid = self._next_session()
            self.send_raw(f"ARM {sid}")
            if not self._mock:
                deadline = time.monotonic() + 0.6
                while time.monotonic() < deadline:
                    with self._lock:
                        if self.state["armed"]:
                            break
                    time.sleep(0.04)

    def aim(self, pan_deg: float, tilt_deg: float) -> dict[str, Any]:
        """Low-latency interruptible aim for joystick/drag/hold-to-jog (no 120ms sleep)."""
        self.ensure_armed()
        p = max(-75.0, min(70.0, float(pan_deg)))
        t = max(-130.0, min(30.0, float(tilt_deg)))
        self.send_raw(f"AIM {p:.1f} {t:.1f}")
        with self._lock:
            if self.state["armed"]:
                self.state["pan_deg"] = round(p, 1)
                self.state["tilt_deg"] = round(t, 1)
            return dict(self.state)

    def aim_jog(self, dpan_deg: float, dtilt_deg: float) -> dict[str, Any]:
        with self._lock:
            p = self.state["pan_deg"] + float(dpan_deg)
            t = self.state["tilt_deg"] + float(dtilt_deg)
        return self.aim(p, t)

    def apply_homography(self, hom: dict[str, Any]) -> dict[str, Any]:
        tref = float(hom["tref_deg"])
        h = hom["h"]
        if len(h) != 8:
            raise ValueError("单应矩阵必须包含 8 个归一化系数。")
        coeffs = " ".join(f"{float(v):.6f}" for v in h)
        self.send_raw(f"SQHOMOG {tref:.4f} {coeffs}")
        return self.get_status()

    def goto(self, pan_deg: float, tilt_deg: float) -> dict[str, Any]:
        self.ensure_armed()
        p = max(-75.0, min(70.0, float(pan_deg)))
        t = max(-130.0, min(30.0, float(tilt_deg)))
        self.send_raw(f"GOTO {p:.1f} {t:.1f}")
        if not self._mock:
            time.sleep(0.12)
        return self.get_status()

    def jog(self, dpan_deg: float, dtilt_deg: float) -> dict[str, Any]:
        with self._lock:
            p = self.state["pan_deg"] + float(dpan_deg)
            t = self.state["tilt_deg"] + float(dtilt_deg)
        return self.goto(p, t)

    def home(self) -> dict[str, Any]:
        self.ensure_armed()
        self.send_raw("HOME")
        if not self._mock:
            time.sleep(0.12)
        return self.get_status()

    def square(self, laps: int = 1) -> dict[str, Any]:
        self.ensure_armed()
        self.send_raw(f"SQUARE {laps}")
        return self.get_status()

    def corners(self) -> dict[str, Any]:
        self.ensure_armed()
        self.send_raw("CORNERS")
        return self.get_status()

    def start_scan(self) -> dict[str, Any]:
        self.ensure_armed()
        self.send_raw("START")
        return self.get_status()

    def apply_square_corners(self, corners: list[dict[str, Any]]) -> dict[str, Any]:
        if len(corners) != 4:
            raise ValueError("必须提供恰好 4 个顺时针角点（TL -> TR -> BR -> BL）。")
        args = []
        for cp in corners:
            p = float(cp["pan_deg"])
            t = float(cp["tilt_deg"])
            args.append(f"{p:.2f} {t:.2f}")
        self.send_raw("SQCORNERS " + " ".join(args))
        return self.get_status()

    def apply_geometry(self, geom: dict[str, Any], rows: int = 6, cols: int = 6) -> dict[str, Any]:
        h_cm = float(geom["height_mm"]) / 10.0
        y0_cm = float(geom["y_near_mm"]) / 10.0
        y1_cm = float(geom["y_far_mm"]) / 10.0
        xh_cm = float(geom["x_half_mm"]) / 10.0
        tref_deg = float(geom["tilt_ref_cdeg"]) / 100.0
        self.send_raw(f"GEOM {h_cm:.1f} {y0_cm:.1f} {y1_cm:.1f} {xh_cm:.1f} {tref_deg:.1f} {rows} {cols}")
        return self.get_status()

    def goto_ground_point(self, x_mm: float, y_mm: float, geom: dict[str, Any]) -> dict[str, Any]:
        pan_deg, tilt_deg = predict_angles(
            float(x_mm),
            float(y_mm),
            float(geom["height_mm"]),
            float(geom["tilt_ref_cdeg"]) / 100.0,
            float(geom.get("pan_offset_cdeg", 0.0)) / 100.0,
        )
        return self.goto(pan_deg, tilt_deg)

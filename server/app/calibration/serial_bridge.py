"""Thread-safe ESP32 serial bridge with checked acks, STOP latch, and client lease."""
from __future__ import annotations

import collections
import re
import threading
import time
from typing import Any, Callable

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

LASER_WARNING = "STOP 仅请求撤去舵机 PWM 并解除授权，不会切断外接常亮激光头电源；请保留独立物理开关。"


class DeviceCommandError(RuntimeError):
    """Raised when a connected device rejects a command or fails to acknowledge in time."""

    def __init__(self, message: str, delivery: str, reply: str = "") -> None:
        super().__init__(message)
        self.delivery = delivery  # "rejected" | "timeout"
        self.reply = reply


class GimbalSerialBridge:
    """Supervises connection to ESP32 laser_scan_demo (COMx @ 115200) or MOCK mode."""

    def __init__(self, serial_factory: Callable[[], Any] | None = None, client_lease_sec: float = 3.5) -> None:
        self._lock = threading.RLock()
        self._cmd_lock = threading.Lock()
        self._rx_cond = threading.Condition(self._lock)
        self._serial_factory = serial_factory
        self._ser: Any = None
        self._port: str = ""
        self._baud: int = 115200
        self._mock: bool = False
        self._connected: bool = False
        self._session: int = int(time.time())
        self._logs: collections.deque[dict[str, str]] = collections.deque(maxlen=300)

        # Per-connection lifecycle (avoids stale threads on reconnect)
        self._conn_id: int = 0
        self._conn_stop_evt: threading.Event | None = None
        self._hb_thread: threading.Thread | None = None
        self._rx_thread: threading.Thread | None = None

        # Synchronous response tracking (each event is [seq, line, consumed])
        self._rx_seq: int = 0
        self._rx_events: collections.deque[list[Any]] = collections.deque(maxlen=128)

        # STOP latch & control-epoch revocation barrier
        self._stop_latched: bool = False
        self._control_epoch: int = 0
        self._last_stop_reason: str = ""
        self._device_stop_confirmed: bool = False
        self._pending_arm_session: int | None = None
        self._pending_arm_epoch: int | None = None
        self._min_valid_arm_session: int = 0
        self._stop_timeout_sticky: bool = False

        # Control client lease (halt PING & stop on disconnect/expiry)
        self._ws_seq: int = 0
        self._active_ws_ids: set[int] = set()
        self._last_client_seen_mono: float = 0.0
        self._client_lease_sec: float = float(client_lease_sec)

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
            "t_obj_c": None,
            "t_amb_c": None,
            "ir_valid": False,
            "ir_offset_pan_deg": -1.0,
            "ir_offset_tilt_deg": 0.3,
            "session": self._session,
            "stop_latched": False,
            "control_epoch": 0,
            "last_stop_reason": "",
            "device_stop_confirmed": False,
            "sync_uncertain": False,
            "last_timeout_cmd": "",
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

    def get_control_epoch(self) -> int:
        with self._lock:
            return self._control_epoch

    def get_logs(self, limit: int = 100) -> list[dict[str, str]]:
        with self._lock:
            items = list(self._logs)
            return items[-limit:]

    def _next_session(self) -> int:
        now_sec = int(time.time())
        if self._session < now_sec:
            self._session = now_sec
        if self._session < self._min_valid_arm_session:
            self._session = self._min_valid_arm_session
        sid = self._session
        self._session += 1
        self.state["session"] = sid
        return sid

    def _sync_barrier_state(self) -> None:
        self.state["stop_latched"] = self._stop_latched
        self.state["control_epoch"] = self._control_epoch
        self.state["last_stop_reason"] = self._last_stop_reason
        self.state["device_stop_confirmed"] = self._device_stop_confirmed

    def _trip_stop_barrier(self, reason: str, confirmed: bool = False) -> None:
        self._pending_arm_session = None
        self._pending_arm_epoch = None
        self._min_valid_arm_session = max(self._min_valid_arm_session, self._session)
        self._stop_latched = True
        self._control_epoch += 1
        self._last_stop_reason = reason
        self._device_stop_confirmed = confirmed
        self.state["mode"] = "IDLE"
        self.state["armed"] = False
        self.state["pwm"] = False
        self._sync_barrier_state()
        self._rx_cond.notify_all()

    def _record_rx_event(self, line: str) -> None:
        self._rx_seq += 1
        self._rx_events.append([self._rx_seq, line, False])
        self._rx_cond.notify_all()

    # --- Control client lease & WS epoch ---
    def touch_client_lease(self) -> None:
        with self._lock:
            self._last_client_seen_mono = time.monotonic()

    def register_ws_client(self) -> tuple[int, int]:
        with self._lock:
            self._ws_seq += 1
            ws_id = self._ws_seq
            self._active_ws_ids.add(ws_id)
            self._last_client_seen_mono = time.monotonic()
            return ws_id, self._control_epoch

    def is_ws_epoch_valid(self, ws_epoch: int) -> bool:
        with self._lock:
            return ws_epoch == self._control_epoch and not self._stop_latched and bool(self.state["armed"])

    def unregister_ws_client(self, ws_id: int) -> dict[str, Any] | None:
        should_stop = False
        with self._lock:
            self._active_ws_ids.discard(ws_id)
            if not self._active_ws_ids and self._connected:
                if self.state["armed"] or self.state["pwm"] or self.state["mode"] != "IDLE":
                    should_stop = True
        if should_stop:
            return self.stop(reason="client_disconnected", timeout_s=0.6)
        return None

    # --- Connection lifecycle ---
    def connect(self, port: str, baud: int = 115200) -> dict[str, Any]:
        self.disconnect()
        with self._lock:
            self._port = port
            self._baud = baud
            self._logs.clear()
            self._rx_events.clear()
            self._stop_latched = False
            self._last_stop_reason = ""
            self._device_stop_confirmed = False
            self._stop_timeout_sticky = False
            self.state["sync_uncertain"] = False
            self.state["last_timeout_cmd"] = ""
            self._last_client_seen_mono = time.monotonic()
            self._sync_barrier_state()

            if port.upper() == "MOCK":
                self._conn_id += 1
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

            if self._serial_factory is not None:
                ser = self._serial_factory()
            else:
                if serial is None:
                    raise RuntimeError("未安装 pyserial，无法打开真实串口。")
                ser = serial.Serial()

            ser.port = port
            ser.baudrate = baud
            ser.timeout = 0.05
            ser.dtr = False
            ser.rts = False
            ser.open()

            self._conn_id += 1
            conn_id = self._conn_id
            stop_evt = threading.Event()
            self._conn_stop_evt = stop_evt
            self._ser = ser
            self._mock = False
            self._connected = True
            self.state.update(
                {
                    "connected": True,
                    "port": port,
                    "mock": False,
                    "mode": "IDLE",
                    "calibrated": False,
                    "armed": False,
                    "pwm": False,
                }
            )
            self._hb_thread = threading.Thread(
                target=self._heartbeat_loop,
                args=(conn_id, stop_evt, ser),
                name=f"thermo-hb-{conn_id}",
                daemon=True,
            )
            self._rx_thread = threading.Thread(
                target=self._rx_loop,
                args=(conn_id, stop_evt, ser),
                name=f"thermo-rx-{conn_id}",
                daemon=True,
            )
            self._hb_thread.start()
            self._rx_thread.start()
            self._log("SYS", f"已连接 {port} @ {baud}（仅在已授权且控制端在线时发送 PING 保活）")
            return dict(self.state)

    def disconnect(self) -> dict[str, Any]:
        stop_result: dict[str, Any] = {
            "stop_requested": False,
            "device_confirmed": False,
            "delivery": "not_connected",
            "reply": "",
        }
        with self._lock:
            was_connected = self._connected
            was_mock = self._mock
            ser = self._ser
            stop_evt = self._conn_stop_evt
            hb_thread = self._hb_thread
            rx_thread = self._rx_thread

        if was_connected:
            # Try requesting and confirming STOP while RX loop is still alive
            stop_result = self.stop(reason="disconnect", timeout_s=0.5)

        with self._lock:
            if stop_evt is not None:
                stop_evt.set()
            if ser is not None and not was_mock:
                try:
                    ser.close()
                except Exception:
                    pass
            self._ser = None
            self._conn_stop_evt = None
            self._hb_thread = None
            self._rx_thread = None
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
            if was_connected:
                self._log("SYS", f"已断开连接（STOP 状态：{stop_result['delivery']}）")
            status = dict(self.state)

        # Join old worker threads outside lock to guarantee no stale thread leaks
        for t in (hb_thread, rx_thread):
            if t is not None and t.is_alive() and t is not threading.current_thread():
                t.join(timeout=2.0)

        return {
            "stop_requested": stop_result["stop_requested"],
            "device_stop_confirmed": stop_result["device_confirmed"],
            "delivery": stop_result["delivery"],
            "reply": stop_result["reply"],
            "laser_warning": LASER_WARNING,
            "status": status,
        }

    def _heartbeat_loop(self, conn_id: int, stop_evt: threading.Event, ser: Any) -> None:
        check_interval = min(0.25, max(0.05, self._client_lease_sec / 2.0))
        last_ping_mono = 0.0
        while not stop_evt.wait(check_interval):
            expire_stop = False
            with self._lock:
                if stop_evt.is_set() or self._conn_id != conn_id or not self._connected or self._ser is not ser:
                    break
                if self._mock:
                    continue
                if self._stop_latched or not self.state["armed"]:
                    continue
                if self.state["sync_uncertain"]:
                    expire_stop = True
                else:
                    now_mono = time.monotonic()
                    client_alive = (now_mono - self._last_client_seen_mono) <= self._client_lease_sec
                    if not client_alive:
                        expire_stop = True
                    elif (now_mono - last_ping_mono) >= 1.0:
                        try:
                            ser.write(b"PING\n")
                            ser.flush()
                            last_ping_mono = now_mono
                        except Exception:
                            pass
            if expire_stop:
                reason = "sync_uncertain" if self.state["sync_uncertain"] else "client_lease_expired"
                self.stop(reason=reason, timeout_s=0.4)

    def _rx_loop(self, conn_id: int, stop_evt: threading.Event, ser: Any) -> None:
        buf = b""
        while not stop_evt.is_set():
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
                    if self._conn_id != conn_id:
                        return
                    self._parse_line(line)
                    if line != "OK PONG":
                        self._log("RX", line)
                        self._record_rx_event(line)

    def _parse_line(self, line: str) -> None:
        m_arm = _OK_ARM_RE.match(line)
        if m_arm:
            ack_sid = int(m_arm.group(1))
            if ack_sid >= self._session:
                self._session = ack_sid + 1
            if (
                self._pending_arm_session is not None
                and ack_sid == self._pending_arm_session
                and ack_sid >= self._min_valid_arm_session
                and self._pending_arm_epoch == self._control_epoch
            ):
                self._stop_latched = False
                self._device_stop_confirmed = False
                self.state["armed"] = True
                self.state["session"] = ack_sid
                self._sync_barrier_state()
            else:
                self._log("SYS", f"忽略迟到或未匹配的 ARM 回执: session={ack_sid}")
            return
        if line.startswith("OK CAL_DEFAULT"):
            self.state["calibrated"] = True
            self.state["armed"] = False
            self.state["pwm"] = False
            return
        if line.startswith("OK STOP"):
            self._trip_stop_barrier(self._last_stop_reason or "device_stop", confirmed=True)
            return
        if (
            line.startswith("EVENT LOCAL_BTN_STOP")
            or line.startswith("FAULT ")
            or "requires ARM" in line
            or line.startswith("ERR STOPPED")
        ):
            self._trip_stop_barrier(line.split()[0], confirmed=True)
            return
        if line.startswith("OK HOME") or line.startswith("OK GOTO") or line.startswith("OK AIM"):
            if not self._stop_latched and not self.state["sync_uncertain"]:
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
            if "returning_home=1" in line and not self._stop_latched:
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
        if line.startswith("OK IR "):
            parsed = self._parse_ir_reply(line)
            if parsed is not None:
                self.state["ir_valid"] = parsed["ir_valid"]
                self.state["t_obj_c"] = parsed["t_obj_c"]
                self.state["t_amb_c"] = parsed["t_amb_c"]
                self.state["ir_status"] = parsed["ir_status"]
                self.state["ir_seq"] = parsed["ir_seq"]
                if parsed["ir_offset_pan_deg"] is not None:
                    self.state["ir_offset_pan_deg"] = parsed["ir_offset_pan_deg"]
                if parsed["ir_offset_tilt_deg"] is not None:
                    self.state["ir_offset_tilt_deg"] = parsed["ir_offset_tilt_deg"]
            return
        if line.startswith("OK IROFFSET "):
            m_off = re.search(r"pan=([+-]?\d+(?:\.\d+)?)\s+tilt=([+-]?\d+(?:\.\d+)?)", line)
            if m_off:
                self.state["ir_offset_pan_deg"] = float(m_off.group(1))
                self.state["ir_offset_tilt_deg"] = float(m_off.group(2))
            return
        m_st = _STATUS_RE.search(line)
        if m_st:
            self.state["mode"] = m_st.group(1)
            self.state["calibrated"] = m_st.group(2) == "1"
            if not self._stop_latched and not self.state["sync_uncertain"]:
                self.state["armed"] = m_st.group(3) == "1"
                self.state["pwm"] = m_st.group(4) == "1"
            self.state["pan_deg"] = float(m_st.group(8))
            self.state["tilt_deg"] = float(m_st.group(9))

    def _send_command_checked_locked(
        self,
        cmd: str,
        ok_prefixes: tuple[str, ...],
        timeout_s: float = 1.2,
        priority_stop: bool = False,
        expected_epoch: int | None = None,
        require_armed: bool = False,
    ) -> dict[str, Any]:
        with self._lock:
            if not self._connected:
                raise RuntimeError("尚未连接云台串口。")
            if not priority_stop:
                if expected_epoch is not None and self._control_epoch != expected_epoch:
                    return {
                        "requested": False,
                        "confirmed": False,
                        "delivery": "preempted_by_stop",
                        "reply": "",
                    }
                if self.state["sync_uncertain"]:
                    return {
                        "requested": False,
                        "confirmed": False,
                        "delivery": "sync_uncertain",
                        "reply": "",
                    }
                if require_armed and (
                    not self.state["calibrated"] or self._stop_latched or not self.state["armed"]
                ):
                    raise PermissionError("云台当前已急停或未授权，请操作者显式点击重新授权（ARM）后再恢复。")

            self._log("TX", cmd)
            if self._mock:
                reply = self._handle_mock(cmd)
                self._parse_line(reply)
                self._log("RX", reply)
                self._record_rx_event(reply)
                if any(reply.startswith(p) for p in ok_prefixes):
                    if priority_stop and not self._stop_timeout_sticky:
                        for ev in self._rx_events:
                            ev[2] = True
                        self.state["sync_uncertain"] = False
                        self.state["last_timeout_cmd"] = ""
                    return {"requested": True, "confirmed": True, "delivery": "confirmed", "reply": reply}
                return {"requested": True, "confirmed": False, "delivery": "rejected", "reply": reply}

            ser = self._ser
            if ser is None:
                raise RuntimeError("串口句柄已关闭。")
            start_seq = self._rx_seq
            start_epoch = self._control_epoch
            ser.write((cmd + "\n").encode("ascii"))
            ser.flush()

            deadline = time.monotonic() + max(0.05, float(timeout_s))
            while True:
                if not priority_stop and self._control_epoch != start_epoch:
                    return {
                        "requested": True,
                        "confirmed": False,
                        "delivery": "preempted_by_stop",
                        "reply": "",
                    }
                for ev in self._rx_events:
                    seq, line, consumed = ev
                    if seq <= start_seq or consumed:
                        continue
                    if not priority_stop and line.startswith("OK STOP"):
                        continue
                    if any(line.startswith(p) for p in ok_prefixes):
                        ev[2] = True
                        if priority_stop and not self._stop_timeout_sticky:
                            for old_ev in self._rx_events:
                                old_ev[2] = True
                            self.state["sync_uncertain"] = False
                            self.state["last_timeout_cmd"] = ""
                        return {"requested": True, "confirmed": True, "delivery": "confirmed", "reply": line}
                    if line.startswith("ERR ") or line.startswith("FAULT "):
                        ev[2] = True
                        return {"requested": True, "confirmed": False, "delivery": "rejected", "reply": line}
                remaining = deadline - time.monotonic()
                if remaining <= 0:
                    self.state["sync_uncertain"] = True
                    self.state["last_timeout_cmd"] = cmd
                    if priority_stop:
                        self._stop_timeout_sticky = True
                    return {"requested": True, "confirmed": False, "delivery": "timeout", "reply": ""}
                self._rx_cond.wait(timeout=remaining)

    def send_command_checked(
        self,
        cmd: str,
        ok_prefixes: tuple[str, ...],
        timeout_s: float = 1.2,
        priority_stop: bool = False,
        expected_epoch: int | None = None,
        require_armed: bool = False,
    ) -> dict[str, Any]:
        cmd = cmd.strip()
        if not cmd:
            return {"requested": False, "confirmed": False, "delivery": "rejected", "reply": ""}
        if priority_stop:
            return self._send_command_checked_locked(
                cmd, ok_prefixes, timeout_s=timeout_s, priority_stop=True
            )
        with self._lock:
            eff_epoch = self._control_epoch if expected_epoch is None else expected_epoch
        with self._cmd_lock:
            return self._send_command_checked_locked(
                cmd,
                ok_prefixes,
                timeout_s=timeout_s,
                priority_stop=False,
                expected_epoch=eff_epoch,
                require_armed=require_armed,
            )

    def send_raw(self, cmd: str, timeout_s: float = 0.6) -> str:
        if "\r" in cmd or "\n" in cmd:
            raise ValueError("原生指令禁止包含换行符。")
        cmd = cmd.strip()
        if not cmd:
            return ""
        op = cmd.split()[0].upper()
        if op == "STOP":
            res = self.stop(reason="raw_stop", timeout_s=max(timeout_s, 0.8))
            return res["reply"] or f"TIMEOUT ({res['delivery']})"
        if op == "ARM":
            raise PermissionError("禁止通过原始串口绕过会话代次发送 ARM，请使用显式授权接口。")
        is_motion = op in ("HOME", "GOTO", "AIM", "SQUARE", "CORNERS", "START")
        with self._lock:
            expected_epoch = self._control_epoch
        with self._cmd_lock:
            with self._lock:
                if not self._connected:
                    raise RuntimeError("尚未连接云台串口。")
                if self._control_epoch != expected_epoch:
                    return "ABORTED (preempted_by_stop)"
                if self.state["sync_uncertain"]:
                    return "REJECTED (sync_uncertain)"
                if is_motion and (
                    not self.state["calibrated"] or self._stop_latched or not self.state["armed"]
                ):
                    raise PermissionError("云台当前已急停或未授权，禁止通过原始串口发送运动指令。")
                self._log("TX", cmd)
                if self._mock:
                    reply = self._handle_mock(cmd)
                    self._parse_line(reply)
                    self._log("RX", reply)
                    self._record_rx_event(reply)
                    return reply
                ser = self._ser
                if ser is None:
                    raise RuntimeError("串口句柄已关闭。")
                start_seq = self._rx_seq
                ser.write((cmd + "\n").encode("ascii"))
                ser.flush()
                deadline = time.monotonic() + max(0.05, float(timeout_s))
                while True:
                    if self._control_epoch != expected_epoch:
                        return "ABORTED (preempted_by_stop)"
                    for ev in self._rx_events:
                        seq, line, consumed = ev
                        if seq <= start_seq or consumed:
                            continue
                        if (
                            line.startswith("OK STOP")
                            or line.startswith("EVENT ")
                            or line.startswith("FAULT ")
                        ):
                            continue
                        ev[2] = True
                        return line
                    remaining = deadline - time.monotonic()
                    if remaining <= 0:
                        self.state["sync_uncertain"] = True
                        self.state["last_timeout_cmd"] = cmd
                        return "TIMEOUT"
                    self._rx_cond.wait(timeout=remaining)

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
            t = max(-70.0, min(125.0, float(parts[2])))
            return f"OK GOTO pan={p:+.1f} tilt={t:+.1f} (hold until STOP/watchdog)"
        if op == "SQSPEED" and len(parts) == 2:
            spd = max(20, min(120, int(parts[1])))
            return f"OK SQSPEED deg_s={spd} (trap cruise)"
        if op == "AIM" and len(parts) == 3:
            if not self.state["armed"]:
                return "ERR AIM requires ARM <session_id>"
            p = max(-75.0, min(70.0, float(parts[1])))
            t = max(-70.0, min(125.0, float(parts[2])))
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

    def _require_armed(self) -> None:
        with self._lock:
            if not self._connected:
                raise RuntimeError("尚未连接云台串口。")
            if not self.state["calibrated"]:
                raise PermissionError("云台尚未校准初始化，请先点击 INIT & ARM。")
            if self._stop_latched or not self.state["armed"]:
                raise PermissionError("云台当前已急停或未授权，请操作者显式点击重新授权（ARM）后再恢复。")

    def _raise_if_unconfirmed(self, res: dict[str, Any], label: str) -> None:
        if not res["confirmed"]:
            detail = f"{label} 未收到设备确认（{res['delivery']}）：{res['reply'] or '无响应'}"
            raise DeviceCommandError(detail, delivery=res["delivery"], reply=res["reply"])

    def stop(self, reason: str = "manual", timeout_s: float = 1.0) -> dict[str, Any]:
        with self._lock:
            self._trip_stop_barrier(reason=reason, confirmed=False)
            connected = self._connected
        if not connected:
            return {
                "stop_requested": True,
                "device_confirmed": False,
                "delivery": "not_connected",
                "reply": "",
                "reason": reason,
                "laser_warning": LASER_WARNING,
                "status": self.get_status(),
            }
        res = self.send_command_checked("STOP", ("OK STOP",), timeout_s=timeout_s, priority_stop=True)
        with self._lock:
            self._device_stop_confirmed = bool(res["confirmed"])
            self._sync_barrier_state()
            status = dict(self.state)
        return {
            "stop_requested": True,
            "device_confirmed": bool(res["confirmed"]),
            "delivery": res["delivery"],
            "reply": res["reply"],
            "reason": reason,
            "laser_warning": LASER_WARNING,
            "status": status,
        }

    def arm(self, expected_epoch: int | None = None) -> dict[str, Any]:
        """Explicit operator confirmation to clear STOP latch and arm the gimbal."""
        with self._lock:
            if not self._connected:
                raise RuntimeError("尚未连接云台串口。")
            if not self.state["calibrated"]:
                raise PermissionError("请先执行 INIT（CAL_DEFAULT VERIFIED）完成基础校准。")
            if self.state["sync_uncertain"]:
                raise PermissionError("串口状态不确定（上一命令超时），请先执行 STOP 确认或重连后再授权。")
            arm_epoch = self._control_epoch if expected_epoch is None else expected_epoch
            if self._control_epoch != arm_epoch:
                raise PermissionError("授权请求因期间触发急停已撤销，未向设备发送。")
            self._last_client_seen_mono = time.monotonic()
            sid = self._next_session()

        with self._cmd_lock:
            with self._lock:
                if self._control_epoch != arm_epoch:
                    self._min_valid_arm_session = max(self._min_valid_arm_session, sid + 1)
                    raise PermissionError("授权请求在排队期间因急停已撤销，未向设备发送。")
                if self.state["sync_uncertain"]:
                    self._min_valid_arm_session = max(self._min_valid_arm_session, sid + 1)
                    raise PermissionError("串口状态不确定，未向设备发送 ARM。")
                self._pending_arm_session = sid
                self._pending_arm_epoch = arm_epoch
            try:
                res = self._send_command_checked_locked(
                    f"ARM {sid}",
                    (f"OK ARM session={sid}",),
                    timeout_s=1.0,
                    priority_stop=False,
                    expected_epoch=arm_epoch,
                )
            finally:
                with self._lock:
                    if self._pending_arm_session == sid:
                        self._pending_arm_session = None
                        self._pending_arm_epoch = None

        if res["delivery"] == "preempted_by_stop":
            with self._lock:
                self._min_valid_arm_session = max(self._min_valid_arm_session, sid + 1)
            raise PermissionError("授权过程中触发急停，已撤销本次 ARM。")
        if not res["confirmed"]:
            with self._lock:
                self._min_valid_arm_session = max(self._min_valid_arm_session, sid + 1)
            self._raise_if_unconfirmed(res, "ARM")
        with self._lock:
            if self._control_epoch != arm_epoch:
                raise PermissionError("授权过程中触发急停，已撤销本次 ARM。")
            self._stop_latched = False
            self._device_stop_confirmed = False
            self._control_epoch += 1
            self.state["armed"] = True
            self._sync_barrier_state()
            return dict(self.state)

    def init_and_arm(self) -> dict[str, Any]:
        with self._lock:
            if not self._connected:
                raise RuntimeError("尚未连接云台串口。")
            if self.state["sync_uncertain"]:
                raise DeviceCommandError(
                    "串口状态不确定（上一命令超时），请先执行 STOP 确认或重连后再初始化。",
                    delivery="sync_uncertain",
                )
            tx_epoch = self._control_epoch
            self.state["calibrated"] = False
            self.state["armed"] = False
            self._last_client_seen_mono = time.monotonic()
        cal_res = self.send_command_checked(
            "CAL_DEFAULT VERIFIED",
            ("OK CAL_DEFAULT",),
            timeout_s=1.8,
            expected_epoch=tx_epoch,
        )
        if cal_res["delivery"] == "preempted_by_stop":
            raise PermissionError("初始化过程中触发急停，已撤销后续授权。")
        self._raise_if_unconfirmed(cal_res, "CAL_DEFAULT VERIFIED")
        return self.arm(expected_epoch=tx_epoch)

    MAX_IR_AGE_MS = 3000

    @staticmethod
    def _parse_ir_reply(line: str) -> dict[str, Any] | None:
        m_obj = re.search(r"\bt_obj=([+-]?\d+(?:\.\d+)?)", line)
        m_amb = re.search(r"\bt_amb=([+-]?\d+(?:\.\d+)?)", line)
        m_val = re.search(r"\bvalid=(\d+)", line)
        if not (m_obj and m_amb and m_val):
            return None
        m_amb_val = re.search(r"\bamb_valid=(\d+)", line)
        m_seq = re.search(r"\bseq=(\d+)", line)
        m_age = re.search(r"\bage_ms=(\d+)", line)
        m_status = re.search(r"\bstatus=([a-zA-Z0-9_]+)", line)
        m_opan = re.search(r"\boffset_pan=([+-]?\d+(?:\.\d+)?)", line)
        m_otilt = re.search(r"\boffset_tilt=([+-]?\d+(?:\.\d+)?)", line)

        has_v2_meta = (m_seq is not None) and (m_age is not None) and (m_status is not None)
        raw_obj = float(m_obj.group(1))
        raw_amb = float(m_amb.group(1))
        val_flag = m_val.group(1) == "1"

        if not has_v2_meta:
            # Legacy protocol without seq/age_ms/status: display-only, never valid measurement
            return {
                "t_obj_c": None,
                "t_amb_c": None,
                "display_t_obj_c": raw_obj if val_flag else None,
                "ir_valid": False,
                "ir_status": "legacy_unverified",
                "ir_protocol": "legacy",
                "ir_seq": int(m_seq.group(1)) if m_seq is not None else None,
                "ir_age_ms": int(m_age.group(1)) if m_age is not None else None,
                "ir_offset_pan_deg": float(m_opan.group(1)) if m_opan is not None else None,
                "ir_offset_tilt_deg": float(m_otilt.group(1)) if m_otilt is not None else None,
            }

        status_str = m_status.group(1).lower()
        seq_val = int(m_seq.group(1))
        age_ms = int(m_age.group(1))
        allowed_statuses = {"ok", "stale", "error", "unmeasured"}
        if status_str not in allowed_statuses:
            ir_valid = False
            eff_status = f"invalid_status:{status_str}"
        elif age_ms > GimbalSerialBridge.MAX_IR_AGE_MS:
            ir_valid = False
            eff_status = "stale"
        elif val_flag and status_str == "ok" and seq_val > 0:
            ir_valid = True
            eff_status = "ok"
        else:
            ir_valid = False
            eff_status = status_str if status_str != "ok" else "error"

        amb_valid = (m_amb_val.group(1) == "1") if m_amb_val is not None else ir_valid
        return {
            "t_obj_c": raw_obj if ir_valid else None,
            "t_amb_c": raw_amb if amb_valid else None,
            "display_t_obj_c": raw_obj if ir_valid else None,
            "ir_valid": ir_valid,
            "ir_status": eff_status,
            "ir_protocol": "v2",
            "ir_seq": seq_val,
            "ir_age_ms": age_ms,
            "ir_offset_pan_deg": float(m_opan.group(1)) if m_opan is not None else None,
            "ir_offset_tilt_deg": float(m_otilt.group(1)) if m_otilt is not None else None,
        }

    def read_ir(self) -> dict[str, Any]:
        with self._cmd_lock:
            res = self._send_command_checked_locked("IR", ("OK IR",), timeout_s=0.8)
        with self._lock:
            if not res.get("confirmed"):
                status = str(res.get("delivery") or "error")
                self.state["ir_valid"] = False
                self.state["t_obj_c"] = None
                self.state["t_amb_c"] = None
                self.state["ir_status"] = status
                self.state["ir_seq"] = None
                self.state["ir_age_ms"] = None
                return {
                    "confirmed": False,
                    "t_obj_c": None,
                    "t_amb_c": None,
                    "display_t_obj_c": None,
                    "ir_valid": False,
                    "ir_status": status,
                    "ir_protocol": "none",
                    "ir_seq": None,
                    "ir_age_ms": None,
                    "reply": res.get("reply", ""),
                    "ir_offset_pan_deg": float(self.state.get("ir_offset_pan_deg", -1.0)),
                    "ir_offset_tilt_deg": float(self.state.get("ir_offset_tilt_deg", 0.3)),
                    "pan_deg": float(self.state.get("pan_deg", 0.0)),
                    "tilt_deg": float(self.state.get("tilt_deg", 0.0)),
                }
            parsed = self._parse_ir_reply(res.get("reply", ""))
            if parsed is None:
                self.state["ir_valid"] = False
                self.state["t_obj_c"] = None
                self.state["t_amb_c"] = None
                self.state["ir_status"] = "parse_error"
                self.state["ir_seq"] = None
                self.state["ir_age_ms"] = None
                return {
                    "confirmed": True,
                    "t_obj_c": None,
                    "t_amb_c": None,
                    "display_t_obj_c": None,
                    "ir_valid": False,
                    "ir_status": "parse_error",
                    "ir_protocol": "unknown",
                    "ir_seq": None,
                    "ir_age_ms": None,
                    "reply": res.get("reply", ""),
                    "ir_offset_pan_deg": float(self.state.get("ir_offset_pan_deg", -1.0)),
                    "ir_offset_tilt_deg": float(self.state.get("ir_offset_tilt_deg", 0.3)),
                    "pan_deg": float(self.state.get("pan_deg", 0.0)),
                    "tilt_deg": float(self.state.get("tilt_deg", 0.0)),
                }
            self.state["ir_valid"] = parsed["ir_valid"]
            self.state["t_obj_c"] = parsed["t_obj_c"]
            self.state["t_amb_c"] = parsed["t_amb_c"]
            self.state["ir_status"] = parsed["ir_status"]
            self.state["ir_seq"] = parsed["ir_seq"]
            self.state["ir_age_ms"] = parsed["ir_age_ms"]
            if parsed["ir_offset_pan_deg"] is not None:
                self.state["ir_offset_pan_deg"] = parsed["ir_offset_pan_deg"]
            if parsed["ir_offset_tilt_deg"] is not None:
                self.state["ir_offset_tilt_deg"] = parsed["ir_offset_tilt_deg"]
            return {
                "confirmed": True,
                "t_obj_c": parsed["t_obj_c"],
                "t_amb_c": parsed["t_amb_c"],
                "display_t_obj_c": parsed["display_t_obj_c"],
                "ir_valid": parsed["ir_valid"],
                "ir_status": parsed["ir_status"],
                "ir_protocol": parsed["ir_protocol"],
                "ir_seq": parsed["ir_seq"],
                "ir_age_ms": parsed["ir_age_ms"],
                "reply": res.get("reply", ""),
                "ir_offset_pan_deg": float(self.state.get("ir_offset_pan_deg", -1.0)),
                "ir_offset_tilt_deg": float(self.state.get("ir_offset_tilt_deg", 0.3)),
                "pan_deg": float(self.state.get("pan_deg", 0.0)),
                "tilt_deg": float(self.state.get("tilt_deg", 0.0)),
            }

    def set_ir_offset(self, dpan_deg: float, dtilt_deg: float) -> dict[str, Any]:
        dp = float(dpan_deg)
        dt = float(dtilt_deg)
        if not (-20.0 <= dp <= 20.0 and -20.0 <= dt <= 20.0):
            raise ValueError("红外偏角补偿须在 [-20, 20] 度内")
        with self._cmd_lock:
            res = self._send_command_checked_locked(
                f"IROFFSET {dp:.2f} {dt:.2f}",
                ("OK IROFFSET",),
                timeout_s=0.8,
            )
        if res.get("confirmed"):
            with self._lock:
                self.state["ir_offset_pan_deg"] = dp
                self.state["ir_offset_tilt_deg"] = dt
        return res

    def aim(self, pan_deg: float, tilt_deg: float) -> dict[str, Any]:
        """Low-latency interruptible aim; never auto-arms after STOP."""
        self._require_armed()
        self.touch_client_lease()
        p = max(-75.0, min(70.0, float(pan_deg)))
        t = max(-70.0, min(125.0, float(tilt_deg)))
        res = self.send_command_checked(
            f"AIM {p:.1f} {t:.1f}", ("OK AIM",), timeout_s=0.3, require_armed=True
        )
        self._raise_if_unconfirmed(res, "AIM")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def aim_jog(self, dpan_deg: float, dtilt_deg: float) -> dict[str, Any]:
        with self._lock:
            p = self.state["pan_deg"] + float(dpan_deg)
            t = self.state["tilt_deg"] + float(dtilt_deg)
        return self.aim(p, t)

    def apply_homography(self, hom: dict[str, Any], expected_epoch: int | None = None) -> dict[str, Any]:
        tref = float(hom["tref_deg"])
        h = hom["h"]
        if len(h) != 8:
            raise ValueError("单应矩阵必须包含 8 个归一化系数。")
        coeffs = " ".join(f"{float(v):.6f}" for v in h)
        res = self.send_command_checked(
            f"SQHOMOG {tref:.4f} {coeffs}",
            ("OK SQHOMOG",),
            timeout_s=1.2,
            expected_epoch=expected_epoch,
        )
        self._raise_if_unconfirmed(res, "SQHOMOG")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def goto(self, pan_deg: float, tilt_deg: float) -> dict[str, Any]:
        self._require_armed()
        self.touch_client_lease()
        p = max(-75.0, min(70.0, float(pan_deg)))
        t = max(-70.0, min(125.0, float(tilt_deg)))
        res = self.send_command_checked(
            f"GOTO {p:.1f} {t:.1f}", ("OK GOTO",), timeout_s=1.2, require_armed=True
        )
        self._raise_if_unconfirmed(res, "GOTO")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def jog(self, dpan_deg: float, dtilt_deg: float) -> dict[str, Any]:
        with self._lock:
            p = self.state["pan_deg"] + float(dpan_deg)
            t = self.state["tilt_deg"] + float(dtilt_deg)
        return self.goto(p, t)

    def home(self) -> dict[str, Any]:
        self._require_armed()
        self.touch_client_lease()
        res = self.send_command_checked("HOME", ("OK HOME",), timeout_s=1.2, require_armed=True)
        self._raise_if_unconfirmed(res, "HOME")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def square(self, laps: int = 1) -> dict[str, Any]:
        self._require_armed()
        self.touch_client_lease()
        res = self.send_command_checked(
            f"SQUARE {laps}", ("OK SQUARE",), timeout_s=1.2, require_armed=True
        )
        self._raise_if_unconfirmed(res, "SQUARE")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def corners(self) -> dict[str, Any]:
        self._require_armed()
        self.touch_client_lease()
        res = self.send_command_checked("CORNERS", ("OK CORNERS",), timeout_s=1.2, require_armed=True)
        self._raise_if_unconfirmed(res, "CORNERS")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def start_scan(self) -> dict[str, Any]:
        self._require_armed()
        self.touch_client_lease()
        res = self.send_command_checked("START", ("OK START",), timeout_s=1.2, require_armed=True)
        self._raise_if_unconfirmed(res, "START")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def set_sqspeed(self, deg_s: int) -> dict[str, Any]:
        res = self.send_command_checked(f"SQSPEED {int(deg_s)}", ("OK SQSPEED",), timeout_s=1.0)
        self._raise_if_unconfirmed(res, "SQSPEED")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def apply_square_corners(
        self, corners: list[dict[str, Any]], expected_epoch: int | None = None
    ) -> dict[str, Any]:
        if len(corners) != 4:
            raise ValueError("必须提供恰好 4 个顺时针角点（TL -> TR -> BR -> BL）。")
        args = []
        for cp in corners:
            p = float(cp["pan_deg"])
            t = float(cp["tilt_deg"])
            args.append(f"{p:.2f} {t:.2f}")
        res = self.send_command_checked(
            "SQCORNERS " + " ".join(args),
            ("OK SQCORNERS",),
            timeout_s=1.2,
            expected_epoch=expected_epoch,
        )
        self._raise_if_unconfirmed(res, "SQCORNERS")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def apply_geometry(
        self, geom: dict[str, Any], rows: int = 6, cols: int = 6, expected_epoch: int | None = None
    ) -> dict[str, Any]:
        h_cm = float(geom["height_mm"]) / 10.0
        y0_cm = float(geom["y_near_mm"]) / 10.0
        y1_cm = float(geom["y_far_mm"]) / 10.0
        xh_cm = float(geom["x_half_mm"]) / 10.0
        tref_deg = float(geom["tilt_ref_cdeg"]) / 100.0
        res = self.send_command_checked(
            f"GEOM {h_cm:.1f} {y0_cm:.1f} {y1_cm:.1f} {xh_cm:.1f} {tref_deg:.1f} {rows} {cols}",
            ("OK GEOM",),
            timeout_s=1.2,
            expected_epoch=expected_epoch,
        )
        self._raise_if_unconfirmed(res, "GEOM")
        return {**res, "device_confirmed": res["confirmed"], "status": self.get_status()}

    def goto_ground_point(self, x_mm: float, y_mm: float, geom: dict[str, Any]) -> dict[str, Any]:
        pan_deg, tilt_deg = predict_angles(
            float(x_mm),
            float(y_mm),
            float(geom["height_mm"]),
            float(geom["tilt_ref_cdeg"]) / 100.0,
            float(geom.get("pan_offset_cdeg", 0.0)) / 100.0,
        )
        return self.goto(pan_deg, tilt_deg)

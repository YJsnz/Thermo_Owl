"""Telemetry repository with contract-key deduplication and event cursors."""
from __future__ import annotations

import json
from datetime import datetime, timezone
from typing import Any

from .db import Database
from .writer import SingleWriter


def utc_now() -> str:
    return datetime.now(timezone.utc).isoformat(timespec="milliseconds")


class TelemetryRepository:
    def __init__(self, database: Database, writer: SingleWriter):
        self.database = database
        self.writer = writer

    def store_message(self, message_type: str, message: dict[str, Any], received_utc: str | None = None) -> dict | None:
        received = received_utc or utc_now()
        payload = json.dumps(message, ensure_ascii=False, separators=(",", ":"), allow_nan=False)

        def operation(conn):
            cursor = conn.execute(
                "INSERT OR IGNORE INTO events(message_type,device,boot_id,seq,t_mono_ms,received_utc,payload_json) VALUES(?,?,?,?,?,?,?)",
                (message_type, message["device"], message["boot_id"], message["seq"], message["t_mono_ms"], received, payload),
            )
            if cursor.rowcount == 0:
                return None
            event_id = int(cursor.lastrowid)
            inserted = 1
            if message_type == "env":
                inserted = conn.execute(
                    "INSERT OR IGNORE INTO env_samples(device,boot_id,seq,t_mono_ms,received_utc,kind,value,unit,flags,event_id) VALUES(?,?,?,?,?,?,?,?,?,?)",
                    (message["device"], message["boot_id"], message["seq"], message["t_mono_ms"], received, message["kind"], message["value"], message["unit"], message["flags"], event_id),
                ).rowcount
            elif message_type == "point":
                inserted = conn.execute(
                    "INSERT OR IGNORE INTO point_samples(device,boot_id,seq,t_mono_ms,received_utc,scan_id,point_id,attempt,cal_id,x_mm,y_mm,t_ms,temperature_centi,flags,event_id) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                    (message["device"], message["boot_id"], message["seq"], message["t_mono_ms"], received, message["scan_id"], message["point_id"], message["attempt"], message["cal_id"], message["x_mm"], message["y_mm"], message["t_ms"], message["T_centi"], message["flags"], event_id),
                ).rowcount
            elif message_type == "os":
                inserted = conn.execute(
                    "INSERT OR IGNORE INTO task_traces(device,boot_id,seq,t_mono_ms,received_utc,task,instance,release_ms,start_ms,finish_ms,due_ms,wait_ms,budget_ms,reason,event_id) VALUES(?,?,?,?,?,?,?,?,?,?,?,?,?,?,?)",
                    (message["device"], message["boot_id"], message["seq"], message["t_mono_ms"], received, message["task"], message["instance"], message["release_ms"], message["start_ms"], message["finish_ms"], message["due_ms"], message["wait_ms"], message["budget_ms"], message["reason"], event_id),
                ).rowcount
            elif message_type == "ack":
                inserted = conn.execute(
                    "INSERT OR IGNORE INTO acknowledgements(device,boot_id,seq,cmd_id,state,received_utc,payload_json) VALUES(?,?,?,?,?,?,?)",
                    (message["device"], message["boot_id"], message["seq"], message["cmd_id"], message["state"], received, payload),
                ).rowcount
                command = conn.execute("SELECT action,ack_state,payload_json FROM commands WHERE device=? AND boot_id=? AND cmd_id=?", (message["device"], message["boot_id"], message["cmd_id"])).fetchone()
                if command is not None:
                    ranks = {None: -1, "accepted": 0, "running": 1, "completed": 2, "canceled": 2, "failed": 2}
                    old_state = command["ack_state"]
                    old_terminal = old_state in {"completed", "canceled", "failed"}
                    if not old_terminal and ranks[message["state"]] >= ranks[old_state]:
                        conn.execute("UPDATE commands SET ack_state=? WHERE device=? AND boot_id=? AND cmd_id=?", (message["state"], message["device"], message["boot_id"], message["cmd_id"]))
            if not inserted:
                conn.execute("DELETE FROM events WHERE event_id=?", (event_id,))
                return None
            conn.execute(
                "INSERT INTO devices(device,boot_id,last_seen_utc,last_message_type,last_seq) VALUES(?,?,?,?,?) "
                "ON CONFLICT(device) DO UPDATE SET boot_id=excluded.boot_id,last_seen_utc=excluded.last_seen_utc,last_message_type=excluded.last_message_type,last_seq=excluded.last_seq",
                (message["device"], message["boot_id"], received, message_type, message["seq"]),
            )
            return {"event_id": event_id, "message_type": message_type, "device": message["device"], "boot_id": message["boot_id"], "seq": message["seq"], "t_mono_ms": message["t_mono_ms"], "received_utc": received, "payload": message}

        return self.writer.submit(operation)

    def get_command(self, device: str, boot_id: str, cmd_id: str) -> dict | None:
        row = self.database.read_one("SELECT * FROM commands WHERE device=? AND boot_id=? AND cmd_id=?", (device, boot_id, cmd_id))
        if row:
            row["payload"] = json.loads(row.pop("payload_json"))
        return row

    def get_device(self, device: str) -> dict | None:
        return self.database.read_one("SELECT * FROM devices WHERE device=?", (device,))

    def command(self, device: str, boot_id: str, cmd_id: str) -> dict | None:
        return self.get_command(device, boot_id, cmd_id)

    def store_command(self, message: dict[str, Any], issued_utc: str, expires_utc: str) -> tuple[bool, dict]:
        def operation(conn):
            old = conn.execute("SELECT * FROM commands WHERE device=? AND boot_id=? AND cmd_id=?", (message["device"], message["boot_id"], message["cmd_id"])).fetchone()
            if old:
                old_payload = json.loads(old["payload_json"])
                expected = {k: v for k, v in message.items() if k != "seq"}
                old_compare = {k: v for k, v in old_payload.items() if k != "seq"}
                if old_compare != expected:
                    raise ValueError("cmd_id already exists with a different payload")
                old_row = dict(old); old_row["payload"] = old_payload
                return False, old_row
            final = dict(message)
            final["seq"] = conn.execute("SELECT COALESCE(MAX(seq)+1,0) FROM commands WHERE device=? AND boot_id=?", (message["device"], message["boot_id"])).fetchone()[0]
            if final["seq"] > 4294967295:
                raise OverflowError("command sequence exhausted for this boot_id")
            payload = json.dumps(final, ensure_ascii=False, separators=(",", ":"))
            conn.execute("INSERT INTO commands(device,boot_id,cmd_id,seq,action,issued_utc,expires_utc,payload_json) VALUES(?,?,?,?,?,?,?,?)",
                         (final["device"], final["boot_id"], final["cmd_id"], final["seq"], final["action"], issued_utc, expires_utc, payload))
            row = dict(conn.execute("SELECT * FROM commands WHERE device=? AND boot_id=? AND cmd_id=?", (final["device"], final["boot_id"], final["cmd_id"])).fetchone())
            row["payload"] = final
            return True, row
        return self.writer.submit(operation)

    def mark_command_delivery(self, device: str, boot_id: str, cmd_id: str, state: str) -> None:
        self.writer.submit(lambda conn: conn.execute("UPDATE commands SET delivery_state=? WHERE device=? AND boot_id=? AND cmd_id=?", (state, device, boot_id, cmd_id)).rowcount)

    def samples(self, table: str, device: str, after_id: int = 0, limit: int = 500, start_utc: str | None = None, end_utc: str | None = None, scan_id: int | None = None) -> list[dict]:
        if table not in {"env_samples", "point_samples", "task_traces"}:
            raise ValueError("unsupported sample table")
        clauses = ["device=?", "id>?"]
        params: list[Any] = [device, after_id]
        if start_utc:
            clauses.append("received_utc>=?"); params.append(start_utc)
        if end_utc:
            clauses.append("received_utc<=?"); params.append(end_utc)
        if table == "point_samples" and scan_id is not None:
            clauses.append("scan_id=?"); params.append(scan_id)
        params.append(min(max(limit, 1), 2000))
        return self.database.read(f"SELECT * FROM {table} WHERE {' AND '.join(clauses)} ORDER BY id LIMIT ?", tuple(params))

    def events_after(self, after_id: int = 0, limit: int = 500, device: str | None = None,
                     boot_id: str | None = None, from_mono_ms: int | None = None,
                     through_mono_ms: int | None = None) -> list[dict]:
        limit = min(max(limit, 1), 2000)
        clauses = ["event_id>?"]
        args: list[Any] = [after_id]
        if device:
            clauses.append("device=?"); args.append(device)
        if boot_id:
            clauses.append("boot_id=?"); args.append(boot_id)
        if from_mono_ms is not None:
            clauses.append("t_mono_ms>=?"); args.append(from_mono_ms)
        if through_mono_ms is not None:
            clauses.append("t_mono_ms<=?"); args.append(through_mono_ms)
        args.append(limit)
        rows = self.database.read(f"SELECT * FROM events WHERE {' AND '.join(clauses)} ORDER BY event_id LIMIT ?", tuple(args))
        for row in rows:
            row["payload"] = json.loads(row.pop("payload_json"))
        return rows

    def devices(self) -> list[dict]:
        return self.database.read("SELECT * FROM devices ORDER BY device")

    def scans(self, device: str, scan_id: int | None = None) -> list[dict]:
        sql = "SELECT device,scan_id,cal_id,COUNT(*) AS point_count,MIN(x_mm) AS min_x_mm,MAX(x_mm) AS max_x_mm,MIN(y_mm) AS min_y_mm,MAX(y_mm) AS max_y_mm,MIN(received_utc) AS first_received_utc,MAX(received_utc) AS last_received_utc FROM point_samples WHERE device=?"
        args: tuple = (device,)
        if scan_id is not None:
            sql += " AND scan_id=?"; args = (device, scan_id)
        sql += " GROUP BY device,scan_id,cal_id ORDER BY scan_id DESC"
        return self.database.read(sql, args)

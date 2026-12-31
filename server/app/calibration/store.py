"""SQLite versioned storage for Thermo_Owl calibration packages."""
from __future__ import annotations

import json
import sqlite3
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

from .validator import validate_calibration_package

DEFAULT_DB_PATH = Path(__file__).resolve().parents[2] / "data" / "calibration.db"


class CalibrationStore:
    def __init__(self, db_path: Path | None = None) -> None:
        self.db_path = Path(db_path) if db_path else DEFAULT_DB_PATH
        self.db_path.parent.mkdir(parents=True, exist_ok=True)
        self._init_db()

    def _connect(self) -> sqlite3.Connection:
        conn = sqlite3.connect(str(self.db_path))
        conn.row_factory = sqlite3.Row
        return conn

    def _init_db(self) -> None:
        with self._connect() as conn:
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS calibration_versions (
                    cal_id INTEGER PRIMARY KEY AUTOINCREMENT,
                    device_id TEXT NOT NULL,
                    created_at TEXT NOT NULL,
                    rmse_mm REAL NOT NULL,
                    max_err_mm REAL NOT NULL,
                    validation_passed INTEGER NOT NULL,
                    clearance_verified INTEGER NOT NULL,
                    is_active INTEGER NOT NULL DEFAULT 0,
                    package_json TEXT NOT NULL,
                    homography_json TEXT
                )
                """
            )
            cols = {r["name"] for r in conn.execute("PRAGMA table_info(calibration_versions)").fetchall()}
            if "homography_json" not in cols:
                conn.execute("ALTER TABLE calibration_versions ADD COLUMN homography_json TEXT")
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS ir_settings (
                    device_id TEXT PRIMARY KEY,
                    offset_pan_deg REAL NOT NULL,
                    offset_tilt_deg REAL NOT NULL,
                    updated_at TEXT NOT NULL
                )
                """
            )
            conn.execute(
                """
                CREATE TABLE IF NOT EXISTS thermal_scans (
                    scan_id INTEGER PRIMARY KEY AUTOINCREMENT,
                    created_at TEXT NOT NULL,
                    mode TEXT NOT NULL,
                    cal_id INTEGER,
                    status TEXT NOT NULL DEFAULT 'unknown',
                    total INTEGER NOT NULL,
                    done INTEGER NOT NULL,
                    valid_count INTEGER NOT NULL DEFAULT 0,
                    error TEXT NOT NULL DEFAULT '',
                    offset_pan_deg REAL NOT NULL,
                    offset_tilt_deg REAL NOT NULL,
                    t_min_c REAL,
                    t_max_c REAL,
                    t_amb_c REAL,
                    elapsed_s REAL NOT NULL,
                    points_json TEXT NOT NULL,
                    field_json TEXT NOT NULL
                )
                """
            )
            existing_cols = {r[1] for r in conn.execute("PRAGMA table_info(thermal_scans)")}
            if "status" not in existing_cols:
                conn.execute("ALTER TABLE thermal_scans ADD COLUMN status TEXT NOT NULL DEFAULT 'unknown'")
            if "valid_count" not in existing_cols:
                conn.execute("ALTER TABLE thermal_scans ADD COLUMN valid_count INTEGER NOT NULL DEFAULT 0")
            if "error" not in existing_cols:
                conn.execute("ALTER TABLE thermal_scans ADD COLUMN error TEXT NOT NULL DEFAULT ''")
            conn.commit()

    def save_version(
        self,
        package: dict[str, Any],
        activate: bool = False,
        homography: dict[str, Any] | None = None,
    ) -> dict[str, Any]:
        now_iso = datetime.now(timezone.utc).astimezone().isoformat(timespec="seconds")
        candidate = dict(package)
        candidate["cal_id"] = 1
        candidate["created_at"] = now_iso
        schema_errors = validate_calibration_package(candidate)
        if schema_errors:
            raise ValueError("标定包未通过 schema 校验：" + "；".join(schema_errors[:5]))
        can_activate = bool(
            activate
            and package.get("validation_passed") is True
            and package.get("clearance_verified") is True
        )
        hom_json = json.dumps(homography, ensure_ascii=False) if homography is not None else None
        with self._connect() as conn:
            if can_activate:
                conn.execute("UPDATE calibration_versions SET is_active = 0")
            cur = conn.execute(
                """
                INSERT INTO calibration_versions (
                    device_id, created_at, rmse_mm, max_err_mm,
                    validation_passed, clearance_verified, is_active, package_json, homography_json
                ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?)
                """,
                (
                    str(package["device_id"]),
                    now_iso,
                    float(package["validation_rmse_mm"]),
                    float(package["validation_max_err_mm"]),
                    1 if package["validation_passed"] else 0,
                    1 if package["clearance_verified"] else 0,
                    1 if can_activate else 0,
                    "{}",
                    hom_json,
                ),
            )
            cal_id = int(cur.lastrowid)
            stored = dict(candidate)
            stored["cal_id"] = cal_id
            stored["created_at"] = now_iso
            conn.execute(
                "UPDATE calibration_versions SET package_json = ? WHERE cal_id = ?",
                (json.dumps(stored, ensure_ascii=False), cal_id),
            )
            conn.commit()
        return {
            "cal_id": cal_id,
            "is_active": can_activate,
            "status": "active" if can_activate else "draft",
            "package": stored,
            "homography": homography,
        }

    def list_versions(self) -> list[dict[str, Any]]:
        with self._connect() as conn:
            rows = conn.execute(
                """
                SELECT cal_id, device_id, created_at, rmse_mm, max_err_mm,
                       validation_passed, clearance_verified, is_active, package_json, homography_json
                FROM calibration_versions
                ORDER BY cal_id DESC
                """
            ).fetchall()
        out = []
        for r in rows:
            out.append(
                {
                    "cal_id": int(r["cal_id"]),
                    "device_id": r["device_id"],
                    "created_at": r["created_at"],
                    "rmse_mm": float(r["rmse_mm"]),
                    "max_err_mm": float(r["max_err_mm"]),
                    "validation_passed": bool(r["validation_passed"]),
                    "clearance_verified": bool(r["clearance_verified"]),
                    "is_active": bool(r["is_active"]),
                    "package": json.loads(r["package_json"]),
                    "homography": json.loads(r["homography_json"]) if r["homography_json"] else None,
                }
            )
        return out

    def get_active(self) -> dict[str, Any] | None:
        with self._connect() as conn:
            row = conn.execute(
                """
                SELECT cal_id, is_active, package_json, homography_json
                FROM calibration_versions
                WHERE is_active = 1
                ORDER BY cal_id DESC
                LIMIT 1
                """
            ).fetchone()
        if not row:
            return None
        return {
            "cal_id": int(row["cal_id"]),
            "is_active": True,
            "package": json.loads(row["package_json"]),
            "homography": json.loads(row["homography_json"]) if row["homography_json"] else None,
        }

    def get_version(self, cal_id: int) -> dict[str, Any] | None:
        with self._connect() as conn:
            row = conn.execute(
                "SELECT cal_id, is_active, package_json, homography_json FROM calibration_versions WHERE cal_id = ?",
                (int(cal_id),),
            ).fetchone()
        if not row:
            return None
        return {
            "cal_id": int(row["cal_id"]),
            "is_active": bool(row["is_active"]),
            "package": json.loads(row["package_json"]),
            "homography": json.loads(row["homography_json"]) if row["homography_json"] else None,
        }

    def save_ir_offset(
        self,
        offset_pan_deg: float,
        offset_tilt_deg: float,
        device_id: str = "esp32-gimbal-01",
    ) -> dict[str, Any]:
        now_iso = datetime.now(timezone.utc).astimezone().isoformat(timespec="seconds")
        with self._connect() as conn:
            conn.execute(
                """
                INSERT INTO ir_settings (device_id, offset_pan_deg, offset_tilt_deg, updated_at)
                VALUES (?, ?, ?, ?)
                ON CONFLICT(device_id) DO UPDATE SET
                    offset_pan_deg = excluded.offset_pan_deg,
                    offset_tilt_deg = excluded.offset_tilt_deg,
                    updated_at = excluded.updated_at
                """,
                (str(device_id), float(offset_pan_deg), float(offset_tilt_deg), now_iso),
            )
            conn.commit()
        return {
            "device_id": str(device_id),
            "offset_pan_deg": float(offset_pan_deg),
            "offset_tilt_deg": float(offset_tilt_deg),
            "updated_at": now_iso,
        }

    def get_ir_offset(self, device_id: str = "esp32-gimbal-01") -> dict[str, Any] | None:
        with self._connect() as conn:
            row = conn.execute(
                "SELECT device_id, offset_pan_deg, offset_tilt_deg, updated_at FROM ir_settings WHERE device_id = ?",
                (str(device_id),),
            ).fetchone()
        if not row:
            return None
        return {
            "device_id": row["device_id"],
            "offset_pan_deg": float(row["offset_pan_deg"]),
            "offset_tilt_deg": float(row["offset_tilt_deg"]),
            "updated_at": row["updated_at"],
        }

    def save_thermal_scan(self, scan_state: dict[str, Any], cal_id: int | None = None) -> int:
        now_iso = datetime.now(timezone.utc).astimezone().isoformat(timespec="seconds")
        field = scan_state.get("field") or {}
        pts = scan_state.get("points", [])
        valid_count = int(
            scan_state.get("valid_count", sum(1 for p in pts if p.get("valid") and p.get("t_obj_c") is not None))
        )
        status = str(scan_state.get("status") or "unknown")
        err_msg = str(scan_state.get("error") or "")
        with self._connect() as conn:
            cur = conn.execute(
                """
                INSERT INTO thermal_scans (
                    created_at, mode, cal_id, status, total, done, valid_count, error,
                    offset_pan_deg, offset_tilt_deg,
                    t_min_c, t_max_c, t_amb_c, elapsed_s,
                    points_json, field_json
                ) VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)
                """,
                (
                    now_iso,
                    str(scan_state.get("mode", "GRID_7x7")),
                    int(cal_id) if cal_id is not None else None,
                    status,
                    int(scan_state.get("total", 0)),
                    int(scan_state.get("done", 0)),
                    valid_count,
                    err_msg,
                    float(scan_state.get("offset_pan_deg", 0.0)),
                    float(scan_state.get("offset_tilt_deg", 0.0)),
                    field.get("t_min_c"),
                    field.get("t_max_c"),
                    field.get("t_amb_c"),
                    float(scan_state.get("elapsed_s", 0.0)),
                    json.dumps(pts, ensure_ascii=False),
                    json.dumps(field, ensure_ascii=False),
                ),
            )
            conn.commit()
            return int(cur.lastrowid)

    def list_thermal_scans(self, limit: int = 20) -> list[dict[str, Any]]:
        with self._connect() as conn:
            rows = conn.execute(
                """
                SELECT scan_id, created_at, mode, cal_id, status, total, done, valid_count, error,
                       offset_pan_deg, offset_tilt_deg, t_min_c, t_max_c, t_amb_c, elapsed_s
                FROM thermal_scans
                ORDER BY scan_id DESC
                LIMIT ?
                """,
                (max(1, min(100, int(limit))),),
            ).fetchall()
        return [
            {
                "scan_id": int(r["scan_id"]),
                "created_at": r["created_at"],
                "mode": r["mode"],
                "cal_id": int(r["cal_id"]) if r["cal_id"] is not None else None,
                "status": str(r["status"] or "unknown"),
                "total": int(r["total"]),
                "done": int(r["done"]),
                "valid_count": int(r["valid_count"]),
                "error": str(r["error"] or ""),
                "offset_pan_deg": float(r["offset_pan_deg"]),
                "offset_tilt_deg": float(r["offset_tilt_deg"]),
                "t_min_c": r["t_min_c"],
                "t_max_c": r["t_max_c"],
                "t_amb_c": r["t_amb_c"],
                "elapsed_s": float(r["elapsed_s"]),
            }
            for r in rows
        ]

    def get_thermal_scan(self, scan_id: int) -> dict[str, Any] | None:
        with self._connect() as conn:
            row = conn.execute(
                """
                SELECT scan_id, created_at, mode, cal_id, status, total, done, valid_count, error,
                       offset_pan_deg, offset_tilt_deg, t_min_c, t_max_c, t_amb_c, elapsed_s,
                       points_json, field_json
                FROM thermal_scans
                WHERE scan_id = ?
                """,
                (int(scan_id),),
            ).fetchone()
        if not row:
            return None
        return {
            "scan_id": int(row["scan_id"]),
            "running": False,
            "created_at": row["created_at"],
            "mode": row["mode"],
            "cal_id": int(row["cal_id"]) if row["cal_id"] is not None else None,
            "status": str(row["status"] or "unknown"),
            "total": int(row["total"]),
            "done": int(row["done"]),
            "valid_count": int(row["valid_count"]),
            "current_index": -1,
            "use_ir_offset": True,
            "offset_pan_deg": float(row["offset_pan_deg"]),
            "offset_tilt_deg": float(row["offset_tilt_deg"]),
            "elapsed_s": float(row["elapsed_s"]),
            "points": json.loads(row["points_json"]),
            "field": json.loads(row["field_json"]),
            "error": str(row["error"] or ""),
        }

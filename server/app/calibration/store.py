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

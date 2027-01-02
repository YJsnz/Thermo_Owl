"""Unit and integration tests for the secure server-side DeepSeek assistant proxy."""
from __future__ import annotations

import contextlib
import json
import sqlite3
import tempfile
import unittest
import urllib.error
import urllib.request
from pathlib import Path

from fastapi.testclient import TestClient

from server.app.assistant import router as assistant_router
from server.app.assistant.service import AssistantService, _NoRedirectHandler
from server.app.calibration.router import get_control_token
from server.app.config import Settings
from server.app.main import create_app


class _FakeHttpResponse:
    def __init__(self, payload: dict, status: int = 200) -> None:
        self._payload = payload
        self.status = status

    def read(self, n: int = -1) -> bytes:
        data = json.dumps(self._payload, ensure_ascii=False).encode("utf-8")
        return data if n < 0 else data[:n]

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        return False


class _BrokenRepo:
    def devices(self):
        raise RuntimeError("db unavailable")


class AssistantProxyTests(unittest.TestCase):
    def test_all_routes_require_token_and_enforce_body_size(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            settings = Settings(database_path=Path(tmp) / "t.db", mqtt_enabled=False, mqtt_host="")
            app = create_app(settings=settings)
            with TestClient(app) as client:
                self.assertEqual(client.get("/api/v1/assistant/config").status_code, 403)
                for path in (
                    "/api/v1/assistant/config",
                    "/api/v1/assistant/test",
                    "/api/v1/assistant/environment-advice",
                    "/api/v1/assistant/scheduler-agent",
                    "/api/v1/assistant/chat",
                ):
                    resp = client.post(path, json={"prompt": "hi"})
                    self.assertEqual(resp.status_code, 403, f"expected 403 on {path}")

                headers = {"X-Thermo-Token": get_control_token()}
                # Atomic update: invalid model must NOT replace existing api_key
                r_save = client.post(
                    "/api/v1/assistant/config",
                    json={"api_key": "sk-1234567890abcd", "model": "deepseek-reasoner"},
                    headers=headers,
                )
                self.assertEqual(r_save.status_code, 200)
                r_bad = client.post(
                    "/api/v1/assistant/config",
                    json={"api_key": "sk-shouldnotreplace", "model": "invalid-model"},
                    headers=headers,
                )
                self.assertEqual(r_bad.status_code, 422)
                status = client.get("/api/v1/assistant/config", headers=headers).json()
                self.assertEqual(status["masked_key"], "sk-****abcd")
                self.assertEqual(status["model"], "deepseek-reasoner")

                # Oversized prompt payload -> 413
                r_big = client.post(
                    "/api/v1/assistant/scheduler-agent",
                    json={"prompt": "A" * 20000},
                    headers=headers,
                )
                self.assertEqual(r_big.status_code, 413)

                # Clear key
                r_clear = client.post("/api/v1/assistant/config", json={"clear": True}, headers=headers)
                self.assertEqual(r_clear.status_code, 200)
                self.assertFalse(r_clear.json()["configured"])

    def test_redirect_handler_refuses_redirect(self) -> None:
        handler = _NoRedirectHandler()
        req = urllib.request.Request(
            "https://api.deepseek.com/models",
            headers={"Authorization": "Bearer sk-secret"},
        )
        with self.assertRaises(urllib.error.HTTPError) as ctx:
            handler.redirect_request(req, None, 302, "Found", {}, "https://evil.example/steal")
        self.assertEqual(ctx.exception.code, 302)

    def test_evidence_reports_db_error_and_fallback_when_unconfigured(self) -> None:
        svc = AssistantService()
        svc.update_config(clear=True)
        ev = svc.gather_evidence(_BrokenRepo())
        self.assertEqual(ev["db_error"], "RuntimeError")
        self.assertIn("读取失败", ev["summary_text"])

        def fake_opener(req, timeout=15):
            if req.full_url.endswith("/models"):
                return _FakeHttpResponse({"data": []}, status=200)
            return _FakeHttpResponse({"choices": [{"message": {"content": "建议穿轻薄长袖。"}}]}, status=200)

        svc_live = AssistantService(http_opener=fake_opener)
        svc_live.update_config(api_key="sk-fakekey12345678", model="deepseek-chat")
        t_res = svc_live.test_connection()
        self.assertTrue(t_res["ok"])
        adv = svc_live.environment_advice({"prompt": "穿衣建议", "source": "SIM", "temp": 24.5}, None)
        self.assertEqual(adv["mode"], "deepseek")
        self.assertEqual(adv["reply"], "建议穿轻薄长袖。")

    def test_gather_evidence_samples_latest_20_of_500_real_events(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            db_path = Path(tmp) / "t.db"
            settings = Settings(database_path=db_path, mqtt_enabled=False, mqtt_host="")
            app = create_app(settings=settings)
            with TestClient(app):
                with contextlib.closing(sqlite3.connect(str(db_path))) as conn:
                    conn.executemany(
                        "INSERT INTO events (message_type, device, boot_id, seq, t_mono_ms, received_utc, payload_json) "
                        "VALUES (?, ?, ?, ?, ?, ?, ?)",
                        [("env", "bearpi-01", "b1", i, i * 1000, "2027-01-02T00:00:00Z", "{}") for i in range(500)],
                    )
                    conn.commit()
                ev = app.state.assistant_service.gather_evidence(app.state.repository)
                self.assertIsNone(ev["db_error"])
                self.assertEqual(ev["total_event_count"], 500)
                self.assertEqual(ev["event_count"], 20)
                self.assertEqual(ev["evidence_ids"], list(range(481, 501)))

    def test_inflight_limit_returns_429(self) -> None:
        acquired = [assistant_router._inflight_sem.acquire(blocking=False) for _ in range(assistant_router.MAX_INFLIGHT_CALLS)]
        try:
            self.assertTrue(all(acquired))
            with tempfile.TemporaryDirectory() as tmp:
                settings = Settings(database_path=Path(tmp) / "t.db", mqtt_enabled=False, mqtt_host="")
                app = create_app(settings=settings)
                with TestClient(app) as client:
                    headers = {"X-Thermo-Token": get_control_token()}
                    r = client.post("/api/v1/assistant/chat", json={"prompt": "hi"}, headers=headers)
                    self.assertEqual(r.status_code, 429)
        finally:
            for ok in acquired:
                if ok:
                    assistant_router._inflight_sem.release()


if __name__ == "__main__":
    unittest.main()

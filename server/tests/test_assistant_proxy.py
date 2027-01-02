"""Unit and integration tests for the secure server-side DeepSeek assistant proxy."""
from __future__ import annotations

import json
import tempfile
import unittest
from pathlib import Path

from fastapi.testclient import TestClient

from server.app.assistant.service import AssistantService
from server.app.calibration.router import get_control_token
from server.app.config import Settings
from server.app.main import create_app


class _FakeHttpResponse:
    def __init__(self, payload: dict, status: int = 200) -> None:
        self._payload = payload
        self.status = status

    def read(self) -> bytes:
        return json.dumps(self._payload, ensure_ascii=False).encode("utf-8")

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        return False


class AssistantProxyTests(unittest.TestCase):
    def test_config_requires_token_and_masks_key(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            settings = Settings(database_path=Path(tmp) / "t.db", mqtt_enabled=False, mqtt_host="")
            app = create_app(settings=settings)
            with TestClient(app) as client:
                # Without token -> 403
                r_unauth = client.post("/api/v1/assistant/config", json={"api_key": "sk-test1234567890"})
                self.assertEqual(r_unauth.status_code, 403)

                r_test_unauth = client.post("/api/v1/assistant/test")
                self.assertEqual(r_test_unauth.status_code, 403)

                # With control token -> saves & masks key
                headers = {"X-Thermo-Token": get_control_token()}
                r_save = client.post(
                    "/api/v1/assistant/config",
                    json={"api_key": "sk-1234567890abcd", "model": "deepseek-reasoner"},
                    headers=headers,
                )
                self.assertEqual(r_save.status_code, 200)
                data = r_save.json()
                self.assertTrue(data["configured"])
                self.assertEqual(data["masked_key"], "sk-****abcd")
                self.assertEqual(data["model"], "deepseek-reasoner")
                self.assertEqual(data["source"], "runtime")

                # Clear key
                r_clear = client.post("/api/v1/assistant/config", json={"clear": True}, headers=headers)
                self.assertEqual(r_clear.status_code, 200)
                self.assertFalse(r_clear.json()["configured"])

    def test_fallback_when_unconfigured_and_deepseek_when_mocked(self) -> None:
        svc = AssistantService()
        svc.update_config(clear=True)
        fb = svc.environment_advice({"prompt": "穿衣建议", "source": "SIM", "temp": 24.5}, None)
        self.assertEqual(fb["mode"], "fallback")
        self.assertEqual(fb["reply"], "")

        def fake_opener(req, timeout=15):
            if req.full_url.endswith("/models"):
                return _FakeHttpResponse({"data": []}, status=200)
            return _FakeHttpResponse({"choices": [{"message": {"content": "建议穿轻薄长袖。"}}]}, status=200)

        svc_live = AssistantService(http_opener=fake_opener)
        svc_live.update_config(api_key="sk-fakekey12345678", model="deepseek-chat")
        t_res = svc_live.test_connection()
        self.assertTrue(t_res["ok"])
        self.assertEqual(t_res["status_code"], 200)

        adv = svc_live.environment_advice({"prompt": "穿衣建议", "source": "SIM", "temp": 24.5}, None)
        self.assertEqual(adv["mode"], "deepseek")
        self.assertEqual(adv["reply"], "建议穿轻薄长袖。")


if __name__ == "__main__":
    unittest.main()

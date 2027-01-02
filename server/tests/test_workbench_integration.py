"""Integration tests for OwlLAB workbench session bootstrap and WS auth."""
from __future__ import annotations

import tempfile
import unittest
from pathlib import Path

from fastapi.testclient import TestClient

from server.app.config import Settings
from server.app.main import create_app


class WorkbenchIntegrationTests(unittest.TestCase):
    def test_session_endpoint_sets_httponly_cookie_and_allows_ws_events(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            settings = Settings(
                database_path=Path(tmp) / "telemetry.db",
                mqtt_enabled=False,
                mqtt_host="",
            )
            app = create_app(settings=settings)
            with TestClient(app) as client:
                resp = client.get("/api/v1/session")
                self.assertEqual(resp.status_code, 200)
                self.assertEqual(resp.json(), {"ok": True})
                self.assertIn("thermo_session", resp.cookies)
                # Ensure token is NOT leaked in JSON body
                self.assertNotIn("token", resp.json())

                # WS handshake succeeds using the HttpOnly session cookie
                with client.websocket_connect("/api/v1/ws/events?after_id=0"):
                    pass

    def test_workbench_html_routes_inject_token_and_cookie(self) -> None:
        with tempfile.TemporaryDirectory() as tmp:
            settings = Settings(
                database_path=Path(tmp) / "telemetry.db",
                mqtt_enabled=False,
                mqtt_host="",
            )
            app = create_app(settings=settings)
            with TestClient(app) as client:
                for path in ("/", "/environment", "/diagnostics", "/map", "/assistant", "/legacy"):
                    resp = client.get(path)
                    self.assertEqual(resp.status_code, 200, msg=f"failed path {path}")
                    self.assertIn('name="thermo-token"', resp.text)
                    self.assertIn("thermo_session", resp.cookies)


if __name__ == "__main__":
    unittest.main()

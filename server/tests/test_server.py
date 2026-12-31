from __future__ import annotations

import json
import tempfile
import threading
import time
import unittest
from concurrent.futures import ThreadPoolExecutor
from datetime import datetime, timedelta, timezone
from pathlib import Path

from fastapi.testclient import TestClient

from experiments.analyze import metrics as cli_metrics
from server.app.config import ROOT, Settings
from server.app.experiments.metrics import metrics_from_rows
from server.app.main import create_app
from server.app.mqtt.client import MqttClient, MqttUnavailable
from server.app.mqtt.ingest import MessageIngestor
from server.app.mqtt.topics import parse_topic
from server.app.mqtt.validation import ContractValidator, ProtocolError
from server.app.replay.service import replay_events
from server.app.storage.db import Database
from server.app.storage.repository import TelemetryRepository
from server.app.storage.writer import SingleWriter


def env_message(seq: int, device: str = "bearpi-01", boot_id: str = "boot-a") -> dict:
    return {"schema": "ts/v1/env", "device": device, "boot_id": boot_id, "seq": seq,
            "t_mono_ms": seq * 100, "kind": "air_temperature", "value": 0,
            "unit": "centi_celsius", "flags": 0}


class FakePaho:
    def __init__(self):
        self.on_connect = self.on_disconnect = self.on_message = None
        self.subscriptions = []
        self.published = []
        self.connected = False
        self.reconnect_delays = None

    def reconnect_delay_set(self, min_delay, max_delay):
        self.reconnect_delays = (min_delay, max_delay)

    def connect_async(self, host, port, keepalive):
        self.endpoint = (host, port, keepalive)
        self.connected = True
        if self.on_connect:
            self.on_connect(self, None, None, type("Reason", (), {"is_failure": False})(), None)

    def loop_start(self):
        pass

    def loop_stop(self):
        pass

    def disconnect(self):
        self.connected = False

    def subscribe(self, topic, qos=0):
        self.subscriptions.append((topic, qos))

    def publish(self, topic, payload, qos=0, retain=False):
        if not self.connected:
            return type("Info", (), {"rc": 4, "wait_for_publish": lambda self, timeout=None: None, "is_published": lambda self: False})()
        self.published.append((topic, payload, qos, retain))
        return type("Info", (), {"rc": 0, "wait_for_publish": lambda self, timeout=None: None, "is_published": lambda self: True})()


class ServerTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.db = Database(Path(self.temp.name) / "telemetry.db", ROOT / "server" / "migrations")
        self.db.initialize()
        self.writer = SingleWriter(self.db, batch_size=16)
        self.writer.start()
        self.repo = TelemetryRepository(self.db, self.writer)
        self.validator = ContractValidator(allowed_devices=frozenset({"bearpi-01"}))
        self.events = []
        self.ingestor = MessageIngestor(self.validator, self.repo, self.events.append)

    def tearDown(self):
        self.writer.stop()
        self.temp.cleanup()

    def test_sqlite_schema_insert_read_and_duplicate_dedup(self):
        sample = env_message(3)
        first = self.ingestor.handle("ts/v1/bearpi-01/env", json.dumps(sample))
        duplicate = self.ingestor.handle("ts/v1/bearpi-01/env", json.dumps(sample))
        self.assertIsNotNone(first)
        self.assertIsNone(duplicate)
        rows = self.repo.samples("env_samples", "bearpi-01")
        self.assertEqual(len(rows), 1)
        self.assertEqual(rows[0]["value"], 0)
        self.assertEqual(len(self.repo.events_after()), 1)

    def test_batch_transaction_and_concurrent_writer(self):
        def insert(seq):
            return self.ingestor.handle("ts/v1/bearpi-01/env", json.dumps(env_message(seq)))
        with ThreadPoolExecutor(max_workers=8) as pool:
            results = list(pool.map(insert, range(40)))
        self.assertEqual(sum(item is not None for item in results), 40)
        self.assertEqual(len(self.repo.samples("env_samples", "bearpi-01", limit=100)), 40)
        self.assertEqual(len(self.repo.events_after(limit=100)), 40)

    def test_contract_validation_topic_identity_and_bad_payload(self):
        with self.assertRaises(ValueError):
            parse_topic("ts/v1/bearpi-01/unknown")
        with self.assertRaises(ProtocolError):
            self.ingestor.handle("ts/v1/bearpi-01/env", b"not-json")
        wrong = env_message(1, device="other")
        with self.assertRaises(ProtocolError):
            self.ingestor.handle("ts/v1/bearpi-01/env", json.dumps(wrong))
        with self.assertRaises(ProtocolError):
            self.ingestor.handle("ts/v1/not-allowed/env", json.dumps(env_message(1, device="not-allowed")))
        trace = json.loads((ROOT / "contracts/v1/examples/os_task_trace.json").read_text(encoding="utf-8"))
        trace.update(device="bearpi-01", boot_id="boot-a", seq=1)
        self.assertIsNotNone(self.ingestor.handle("ts/v1/bearpi-01/os", json.dumps(trace)))

    def test_point_scan_query_and_replay(self):
        point = json.loads((ROOT / "contracts/v1/examples/point_surface_temperature.json").read_text(encoding="utf-8"))
        point["device"] = "bearpi-01"; point["boot_id"] = "boot-a"; point["seq"] = 1
        saved = self.ingestor.handle("ts/v1/bearpi-01/point", json.dumps(point))
        self.assertIsNotNone(saved)
        self.assertEqual(len(self.repo.samples("point_samples", "bearpi-01", scan_id=7)), 1)
        self.assertEqual(self.repo.scans("bearpi-01")[0]["point_count"], 1)
        replay = replay_events(self.repo, "bearpi-01", "boot-a", from_mono_ms=123400, through_mono_ms=123400)
        self.assertEqual([item["message_type"] for item in replay["items"]], ["point"])

    def test_command_ack_correlation_and_non_regressing_state(self):
        command = {"schema": "ts/v1/cmd", "device": "bearpi-01", "boot_id": "boot-a", "seq": 0,
                   "kind": "scan", "cmd_id": "c-1", "ttl_ms": 10000, "action": "start",
                   "cal_id": 3, "roi_id": "roi-1", "limit_ms": 30000}
        is_new, _ = self.repo.store_command({k: v for k, v in command.items() if k != "seq"}, "2026-12-31T00:00:00+00:00", "2026-12-31T00:00:10+00:00")
        self.assertTrue(is_new)
        duplicate, _ = self.repo.store_command({k: v for k, v in command.items() if k != "seq"}, "2026-12-31T00:00:01+00:00", "2026-12-31T00:00:11+00:00")
        self.assertFalse(duplicate)
        ack = {"schema": "ts/v1/ack", "device": "bearpi-01", "boot_id": "boot-a", "seq": 0,
               "t_mono_ms": 3, "kind": "scan", "cmd_id": "c-1", "state": "accepted"}
        with self.assertRaises(ProtocolError):
            self.ingestor.handle("ts/v1/bearpi-01/ack", json.dumps({**ack, "cmd_id": "unknown"}))
        self.ingestor.handle("ts/v1/bearpi-01/ack", json.dumps(ack))
        ack.update(seq=1, t_mono_ms=4, state="running", scan_id=9)
        self.ingestor.handle("ts/v1/bearpi-01/ack", json.dumps(ack))
        ack.update(seq=2, t_mono_ms=5, state="accepted")
        self.ingestor.handle("ts/v1/bearpi-01/ack", json.dumps(ack))
        self.assertEqual(self.repo.command("bearpi-01", "boot-a", "c-1")["ack_state"], "running")
        ack.update(seq=3, t_mono_ms=6, state="completed", scan_id=9)
        self.ingestor.handle("ts/v1/bearpi-01/ack", json.dumps(ack))
        ack.update(seq=4, t_mono_ms=7, state="failed", reason="late")
        self.ingestor.handle("ts/v1/bearpi-01/ack", json.dumps(ack))
        self.assertEqual(self.repo.command("bearpi-01", "boot-a", "c-1")["ack_state"], "completed")

    def test_mqtt_disconnect_reconnect_resubscribes_and_qos_publish(self):
        fake = FakePaho()
        settings = Settings(database_path=Path(self.temp.name) / "unused.db", mqtt_host="localhost")
        client = MqttClient(settings, self.ingestor, fake)
        client.start()
        self.assertEqual(fake.endpoint[0], "localhost")
        self.assertEqual(len(fake.subscriptions), 4)
        client._on_disconnect(fake, None, None, None, None)
        client.connected.clear()
        with self.assertRaises(MqttUnavailable):
            client.publish("ts/v1/bearpi-01/cmd", b"{}")
        fake.connected = True
        client._on_connect(fake, None, None, type("Reason", (), {"is_failure": False})(), None)
        self.assertEqual(len(fake.subscriptions), 8)
        client.publish("ts/v1/bearpi-01/cmd", b"{}")
        self.assertEqual(fake.published[0][2], 1)
        client.stop()

    def test_fastapi_rest_websocket_cursor_command_and_shutdown(self):
        fake = FakePaho()
        fake.connected = True
        settings = Settings(database_path=Path(self.temp.name) / "app.db", allowed_devices=frozenset({"bearpi-01"}),
                            mqtt_enabled=True, mqtt_host="test-broker", online_timeout_s=60)
        def factory(cfg, ingestor):
            return MqttClient(cfg, ingestor, fake)
        app = create_app(settings, factory)
        with TestClient(app) as client:
            self.assertTrue(client.get("/api/v1/health").json()["ok"])
            first = client.app.state.ingestor.handle("ts/v1/bearpi-01/env", json.dumps(env_message(1)))
            self.assertEqual(client.get("/api/v1/env?device=bearpi-01").json()["items"][0]["value"], 0)
            self.assertEqual(client.get(f"/api/v1/events?after_id={first['event_id']-1}").json()["items"][0]["event_id"], first["event_id"])
            with client.websocket_connect(f"/api/v1/ws/events?after_id=0&token={app.state.control_token}") as ws:
                catchup = ws.receive_json()
                self.assertEqual(catchup["event_id"], first["event_id"])
                thread = threading.Thread(target=lambda: client.app.state.ingestor.handle("ts/v1/bearpi-01/env", json.dumps(env_message(2))))
                thread.start(); thread.join()
                pushed = ws.receive_json()
                self.assertEqual(pushed["payload"]["seq"], 2)
            point = json.loads((ROOT / "contracts/v1/examples/point_surface_temperature.json").read_text(encoding="utf-8"))
            point.update(device="bearpi-01", boot_id="boot-a", seq=1)
            client.app.state.ingestor.handle("ts/v1/bearpi-01/point", json.dumps(point))
            self.assertEqual(client.get("/api/v1/points?device=bearpi-01&scan_id=7").json()["items"][0]["point_id"], 12)
            self.assertEqual(client.get("/api/v1/scans?device=bearpi-01").json()["items"][0]["scan_id"], 7)
            body = {"device": "bearpi-01", "boot_id": "boot-a", "action": "start", "cal_id": 3, "roi_id": "roi-1", "limit_ms": 30000}
            response = client.post("/api/v1/commands", json=body, headers={"x-thermo-token": app.state.control_token})
            self.assertEqual(response.status_code, 202, response.text)
            self.assertEqual(fake.published[-1][0], "ts/v1/bearpi-01/cmd")
            published_count = len(fake.published)
            duplicate = client.post("/api/v1/commands", json={**body, "cmd_id": response.json()["command"]["cmd_id"]}, headers={"x-thermo-token": app.state.control_token})
            self.assertEqual(duplicate.status_code, 202)
            self.assertTrue(duplicate.json()["duplicate_request"])
            self.assertEqual(len(fake.published), published_count + 1)
            self.assertEqual(json.loads(fake.published[-1][1]), response.json()["command"])
            self.assertEqual(client.get("/api/v1/commands/bearpi-01/boot-a/" + response.json()["command"]["cmd_id"]).status_code, 200)
            self.assertEqual(client.get("/api/v1/experiments/s2_ads_seed2026.csv").json()["metrics"]["misses"], 1030)
            timeout_body = {"device": "bearpi-01", "boot_id": "boot-a", "action": "stop", "cmd_id": "c-timeout", "ttl_ms": 1}
            timeout_response = client.post("/api/v1/commands", json=timeout_body, headers={"x-thermo-token": app.state.control_token})
            self.assertEqual(timeout_response.status_code, 202)
            time.sleep(0.01)
            timeout_status = client.get("/api/v1/commands/bearpi-01/boot-a/c-timeout").json()
            self.assertTrue(timeout_status["ack_timed_out"])
        self.assertFalse(app.state.writer._thread and app.state.writer._thread.is_alive())

    def test_shared_experiment_metrics_match_existing_cli(self):
        path = ROOT / "experiments/results/s2_ads_seed2026.csv"
        via_cli = cli_metrics(path)
        with path.open(encoding="utf-8", newline="") as f:
            import csv
            rows = list(csv.DictReader(f))
        sidecar = path.with_suffix(path.suffix + ".metrics.csv")
        with sidecar.open(encoding="utf-8", newline="") as f:
            import csv
            meta = next(csv.DictReader(f))
        direct = metrics_from_rows(rows, int(meta["duration_ms"]), int(meta["context_switches"]))
        self.assertEqual(via_cli, direct)

    def test_censored_metrics_keep_m2_release_denominator(self):
        rows = [
            {"task_id": "1", "status": "overrun", "censored": "0", "missed": "1", "overrun": "1", "exec_ms": "4", "response_ms": "4", "wait_ms": "0"},
            {"task_id": "1", "status": "censored", "censored": "1", "missed": "0", "overrun": "0", "exec_ms": "2", "response_ms": "0", "wait_ms": "0"},
        ]
        result = metrics_from_rows(rows, duration=10)
        self.assertEqual((result["jobs"], result["finalized_jobs"], result["censored_jobs"]), (2, 1, 1))
        self.assertEqual(result["miss_rate"], 0.5)
        self.assertEqual(result["overrun_rate"], 0.5)


if __name__ == "__main__":
    unittest.main(verbosity=2)

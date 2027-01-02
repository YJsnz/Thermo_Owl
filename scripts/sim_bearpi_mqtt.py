"""Optional BearPi Hi3861 MQTT v1 publisher for LAN broker smoke testing."""
from __future__ import annotations

import argparse
import json
import math
import time
import uuid

import paho.mqtt.client as mqtt


def main() -> None:
    parser = argparse.ArgumentParser()
    parser.add_argument("--host", default="127.0.0.1")
    parser.add_argument("--port", type=int, default=1883)
    parser.add_argument("--device", default="bearpi-sim-01")
    parser.add_argument("--username", default="")
    parser.add_argument("--password", default="")
    parser.add_argument("--interval", type=float, default=2.0)
    args = parser.parse_args()

    client = mqtt.Client(client_id=f"{args.device}-sim")
    if args.username:
        client.username_pw_set(args.username, args.password)
    client.connect(args.host, args.port, keepalive=30)
    client.loop_start()

    boot_id = uuid.uuid4().hex[:8]
    seq = 1
    t0 = time.monotonic()
    print(f"Publishing SIM MQTT v1 telemetry for {args.device} (boot={boot_id}) to {args.host}:{args.port}")
    try:
        while True:
            mono_ms = int((time.monotonic() - t0) * 1000)
            temp_cc = int(round((23.8 + math.sin(seq / 6.0) * 1.1) * 100))
            rh = int(round(52 + math.cos(seq / 7.0) * 4))
            lux = int(round(360 + math.sin(seq / 5.0) * 80))

            env_msgs = [
                {"schema": "ts/v1/env", "device": args.device, "boot_id": boot_id, "seq": seq, "t_mono_ms": mono_ms, "kind": "air_temperature", "value": temp_cc, "unit": "centi_celsius", "flags": 0},
                {"schema": "ts/v1/env", "device": args.device, "boot_id": boot_id, "seq": seq + 1, "t_mono_ms": mono_ms, "kind": "humidity", "value": rh, "unit": "percent_rh", "flags": 0},
                {"schema": "ts/v1/env", "device": args.device, "boot_id": boot_id, "seq": seq + 2, "t_mono_ms": mono_ms, "kind": "illuminance", "value": lux, "unit": "lux", "flags": 0},
            ]
            for msg in env_msgs:
                client.publish(f"ts/v1/{args.device}/env", json.dumps(msg, separators=(",", ":")), qos=1)
            release_ms = mono_ms
            start_ms = mono_ms + 1
            finish_ms = mono_ms + 6
            due_ms = mono_ms + 50
            wait_ms = start_ms - release_ms
            os_msg = {
                "schema": "ts/v1/os",
                "device": args.device,
                "boot_id": boot_id,
                "seq": seq + 3,
                "t_mono_ms": finish_ms,
                "kind": "task_trace",
                "task": "sensor",
                "instance": seq,
                "release_ms": release_ms,
                "start_ms": start_ms,
                "finish_ms": finish_ms,
                "due_ms": due_ms,
                "wait_ms": wait_ms,
                "budget_ms": 20,
                "reason": "ok",
            }
            client.publish(f"ts/v1/{args.device}/os", json.dumps(os_msg, separators=(",", ":")), qos=1)
            print(f"[seq={seq}] T={temp_cc/100:.2f}C RH={rh}% LUX={lux}")
            seq += 4
            time.sleep(args.interval)
    except KeyboardInterrupt:
        pass
    finally:
        client.loop_stop()
        client.disconnect()


if __name__ == "__main__":
    main()

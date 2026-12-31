from __future__ import annotations

import json
import secrets
import uuid
from datetime import datetime, timedelta, timezone

from fastapi import APIRouter, HTTPException, Request

from ...mqtt.topics import topic_for

router = APIRouter()
TERMINAL_ACKS = {"completed", "canceled", "failed"}


def _utc(value: datetime) -> str:
    return value.astimezone(timezone.utc).isoformat(timespec="milliseconds")


@router.post("/commands", status_code=202)
def send_command(request: Request, body: dict):
    token = request.headers.get("x-thermo-token") or request.cookies.get("thermo_session", "")
    expected = request.app.state.control_token
    if not token or not secrets.compare_digest(token, expected):
        raise HTTPException(403, "control token required")
    device, boot_id, action = body.get("device"), body.get("boot_id"), body.get("action")
    if not isinstance(device, str) or not isinstance(boot_id, str) or action not in {"start", "stop"}:
        raise HTTPException(422, "device, boot_id and action are required")
    repo = request.app.state.repository
    current = repo.get_device(device)
    if not current:
        raise HTTPException(409, "device has not established a session")
    if current["boot_id"] != boot_id:
        raise HTTPException(409, "device boot_id is stale")
    age = (datetime.now(timezone.utc) - datetime.fromisoformat(current["last_seen_utc"])).total_seconds()
    if age > request.app.state.settings.online_timeout_s:
        raise HTTPException(409, "device is offline")
    ttl = body.get("ttl_ms", 10000)
    if isinstance(ttl, bool) or not isinstance(ttl, int) or not 1 <= ttl <= 600000:
        raise HTTPException(422, "ttl_ms must be an integer in 1..600000")
    cmd_id = body.get("cmd_id") or request.headers.get("idempotency-key") or uuid.uuid4().hex
    message = {"schema": "ts/v1/cmd", "device": device, "boot_id": boot_id, "kind": "scan", "cmd_id": cmd_id, "ttl_ms": ttl, "action": action}
    if action == "start":
        for name in ("cal_id", "roi_id", "limit_ms"):
            if name not in body:
                raise HTTPException(422, f"{name} is required for start")
            message[name] = body[name]
    # Validate the wire shape before the writer atomically allocates the final seq.
    message["seq"] = 0
    try:
        request.app.state.validator.validate_command(message)
    except Exception as exc:
        raise HTTPException(422, str(exc)) from exc
    now = datetime.now(timezone.utc)
    issued = _utc(now)
    expires = _utc(now + timedelta(milliseconds=ttl))
    try:
        is_new, row = repo.store_command(message, issued, expires)
    except (ValueError, OverflowError) as exc:
        raise HTTPException(409, str(exc)) from exc
    final = row["payload"]
    mqtt_client = request.app.state.mqtt_client
    if mqtt_client is None:
        repo.mark_command_delivery(device, boot_id, cmd_id, "mqtt_disabled")
        raise HTTPException(503, "MQTT is not configured")
    not_expired = datetime.now(timezone.utc) <= datetime.fromisoformat(row["expires_utc"])
    retry_unacknowledged = row["ack_state"] is None and not_expired
    if is_new or row["delivery_state"] != "published" or retry_unacknowledged:
        try:
            mqtt_client.publish(topic_for(device, "cmd"), json.dumps(final, separators=(",", ":")).encode("utf-8"), qos=1)
            repo.mark_command_delivery(device, boot_id, cmd_id, "published")
        except Exception as exc:
            repo.mark_command_delivery(device, boot_id, cmd_id, "publish_failed")
            raise HTTPException(503, str(exc)) from exc
    return {"command": final, "delivery_state": "published", "duplicate_request": not is_new}


@router.get("/commands/{device}/{boot_id}/{cmd_id}")
def command_status(request: Request, device: str, boot_id: str, cmd_id: str):
    row = request.app.state.repository.command(device, boot_id, cmd_id)
    if not row:
        raise HTTPException(404, "command not found")
    ack_deadline = min(datetime.fromisoformat(row["expires_utc"]),
                       datetime.fromisoformat(row["issued_utc"]) + timedelta(seconds=request.app.state.settings.command_ack_timeout_s))
    row["ack_timed_out"] = row["ack_state"] not in TERMINAL_ACKS and datetime.now(timezone.utc) > ack_deadline
    return row

"""DeepSeek HTTPS proxy with fixed base URL, runtime/env key, and SQLite evidence."""
from __future__ import annotations

import contextlib
import json
import os
import sqlite3
import threading
import time
import urllib.error
import urllib.request
from typing import Any

DEEPSEEK_BASE_URL = "https://api.deepseek.com"
ALLOWED_MODELS = frozenset({"deepseek-chat", "deepseek-reasoner"})
MAX_UPSTREAM_BYTES = 256_000


class _NoRedirectHandler(urllib.request.HTTPRedirectHandler):
    """Refuse HTTP redirects so Authorization headers can never be forwarded off-origin."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):
        raise urllib.error.HTTPError(
            req.full_url,
            code,
            f"拒绝非预期重定向 (HTTP {code})",
            headers,
            fp,
        )


def _default_urlopen(req: urllib.request.Request, timeout: float = 15):
    opener = urllib.request.build_opener(_NoRedirectHandler())
    return opener.open(req, timeout=timeout)


def _mask_key(key: str) -> str:
    if not key:
        return ""
    if len(key) <= 8:
        return "****"
    return f"{key[:3]}****{key[-4:]}"


class AssistantService:
    def __init__(self, http_opener=None) -> None:
        self._lock = threading.Lock()
        env_key = os.getenv("DEEPSEEK_API_KEY", "").strip()
        env_model = os.getenv("DEEPSEEK_MODEL", "deepseek-chat").strip()
        self._api_key = env_key
        self._source = "env" if env_key else "none"
        self._model = env_model if env_model in ALLOWED_MODELS else "deepseek-chat"
        self._http_opener = http_opener or _default_urlopen

    def get_status(self) -> dict[str, Any]:
        with self._lock:
            return {
                "configured": bool(self._api_key),
                "masked_key": _mask_key(self._api_key),
                "model": self._model,
                "base_url": DEEPSEEK_BASE_URL,
                "source": self._source,
            }

    def update_config(
        self,
        api_key: str | None = None,
        model: str | None = None,
        clear: bool = False,
    ) -> dict[str, Any]:
        # Validate all fields BEFORE mutating any state (atomic update).
        next_key: str | None = None
        next_source: str | None = None
        next_model: str | None = None

        if clear:
            next_key = ""
            next_source = "none"
        elif api_key is not None:
            cleaned = api_key.strip()
            if not cleaned:
                raise ValueError("API Key 不能为空")
            next_key = cleaned
            next_source = "runtime"

        if model is not None:
            cleaned_model = model.strip()
            if cleaned_model not in ALLOWED_MODELS:
                raise ValueError(f"不支持的模型：{cleaned_model}")
            next_model = cleaned_model

        with self._lock:
            if next_key is not None and next_source is not None:
                self._api_key = next_key
                self._source = next_source
            if next_model is not None:
                self._model = next_model
            return {
                "configured": bool(self._api_key),
                "masked_key": _mask_key(self._api_key),
                "model": self._model,
                "base_url": DEEPSEEK_BASE_URL,
                "source": self._source,
            }

    def test_connection(self) -> dict[str, Any]:
        with self._lock:
            api_key = self._api_key
        if not api_key:
            return {
                "ok": False,
                "status_code": 0,
                "latency_ms": 0,
                "detail": "尚未配置 DeepSeek API Key，请先填写并保存。",
            }
        req = urllib.request.Request(
            f"{DEEPSEEK_BASE_URL}/models",
            method="GET",
            headers={
                "Authorization": f"Bearer {api_key}",
                "Accept": "application/json",
            },
        )
        t0 = time.monotonic()
        try:
            with self._http_opener(req, timeout=8) as resp:
                code = int(getattr(resp, "status", 200))
                latency_ms = int((time.monotonic() - t0) * 1000)
                return {
                    "ok": 200 <= code < 300,
                    "status_code": code,
                    "latency_ms": latency_ms,
                    "detail": f"DeepSeek 连通成功（HTTP {code}，延迟 {latency_ms} ms）",
                }
        except urllib.error.HTTPError as exc:
            latency_ms = int((time.monotonic() - t0) * 1000)
            return {
                "ok": False,
                "status_code": int(exc.code),
                "latency_ms": latency_ms,
                "detail": f"DeepSeek 返回 HTTP {exc.code}，请核对 API Key 或网络配置。",
            }
        except Exception:
            latency_ms = int((time.monotonic() - t0) * 1000)
            return {
                "ok": False,
                "status_code": 0,
                "latency_ms": latency_ms,
                "detail": "连接 DeepSeek 失败，请检查本机网络或代理设置。",
            }

    def gather_evidence(self, repository) -> dict[str, Any]:
        if repository is None:
            return {
                "device_count": 0,
                "event_count": 0,
                "total_event_count": 0,
                "evidence_ids": [],
                "db_error": None,
                "summary_text": "无数据库上下文",
            }
        try:
            devices = repository.devices()
        except Exception as exc:
            return {
                "device_count": 0,
                "event_count": 0,
                "total_event_count": 0,
                "evidence_ids": [],
                "db_error": type(exc).__name__,
                "summary_text": f"数据库读取失败（{type(exc).__name__}），无法核验最新设备与事件",
            }

        evidence_ids: list[int] = []
        total_events = 0
        try:
            db_path = (
                getattr(getattr(repository, "database", None), "path", None)
                or getattr(repository, "path", None)
                or getattr(repository, "database_path", None)
            )
            if db_path is not None:
                with contextlib.closing(sqlite3.connect(str(db_path), timeout=2.0)) as conn:
                    conn.execute("BEGIN")
                    total_events = int(conn.execute("SELECT COUNT(*) FROM events").fetchone()[0])
                    rows = conn.execute(
                        "SELECT event_id FROM events ORDER BY event_id DESC LIMIT 20"
                    ).fetchall()
                evidence_ids = sorted(int(r[0]) for r in rows)
            else:
                rows = repository.events_after(0, 200)
                total_events = len(rows)
                evidence_ids = [int(r["event_id"]) for r in rows if "event_id" in r][-20:]
        except Exception as exc:
            return {
                "device_count": len(devices),
                "event_count": 0,
                "total_event_count": 0,
                "evidence_ids": [],
                "db_error": type(exc).__name__,
                "summary_text": f"已登记设备 {len(devices)} 台；事件读取失败（{type(exc).__name__}）",
            }

        summary = f"已登记设备 {len(devices)} 台，累计遥测事件 {total_events} 条，按录入序采样最近 {len(evidence_ids)} 条"
        if evidence_ids:
            summary += f"（事件 ID: {evidence_ids[0]}..{evidence_ids[-1]}）"
        return {
            "device_count": len(devices),
            "event_count": len(evidence_ids),
            "total_event_count": total_events,
            "evidence_ids": evidence_ids,
            "db_error": None,
            "summary_text": summary,
        }

    def call_deepseek(self, system_prompt: str, user_prompt: str) -> tuple[str | None, str]:
        with self._lock:
            api_key = self._api_key
            model = self._model
        if not api_key:
            return None, model
        body = json.dumps(
            {
                "model": model,
                "messages": [
                    {"role": "system", "content": system_prompt},
                    {"role": "user", "content": user_prompt},
                ],
                "temperature": 0.3,
                "max_tokens": 512,
            },
            ensure_ascii=False,
        ).encode("utf-8")
        req = urllib.request.Request(
            f"{DEEPSEEK_BASE_URL}/chat/completions",
            data=body,
            method="POST",
            headers={
                "Authorization": f"Bearer {api_key}",
                "Content-Type": "application/json",
                "Accept": "application/json",
            },
        )
        try:
            with self._http_opener(req, timeout=15) as resp:
                raw = resp.read(MAX_UPSTREAM_BYTES + 1)
                if len(raw) > MAX_UPSTREAM_BYTES:
                    return None, model
                data = json.loads(raw.decode("utf-8"))
                content = data["choices"][0]["message"]["content"]
                return (str(content).strip() if content else None), model
        except Exception:
            return None, model

    def environment_advice(self, payload: dict[str, Any], repository) -> dict[str, Any]:
        ev = self.gather_evidence(repository)
        prompt = str(payload.get("prompt") or "").strip()[:800]
        src = str(payload.get("source") or "SIM")
        sys_prompt = (
            "你是 OwlLAB 环境监测顾问，回答要简洁、实用、基于数据。"
            "明确标注数据来源，不要编造不存在的测量值，不要声称已执行任何硬件操作。"
        )
        user_prompt = (
            f"数据来源：{src}\n"
            f"当前快照：温度={payload.get('temp')}, 湿度={payload.get('humidity')}, "
            f"光照={payload.get('lux')}, 趋势斜率={payload.get('velocity')}, "
            f"+30s预测={payload.get('forecastTemp')}, CUSUM告警={payload.get('cusumAlerts')}\n"
            f"数据库证据：{ev['summary_text']}\n"
            f"用户提问：{prompt}"
        )
        reply, used_model = self.call_deepseek(sys_prompt, user_prompt)
        if reply:
            return {"mode": "deepseek", "model": used_model, "evidence": ev, "reply": reply}
        return {"mode": "fallback", "model": "local-rules", "evidence": ev, "reply": ""}

    def scheduler_agent(self, payload: dict[str, Any], repository) -> dict[str, Any]:
        ev = self.gather_evidence(repository)
        prompt = str(payload.get("prompt") or "").strip()[:800]
        src = str(payload.get("source") or "SIM")
        telemetry = payload.get("telemetry") or {}
        sys_prompt = (
            "你是 OwlLAB ADS v2 (EDF-VD) 调度诊断助手。"
            "只能提供只读分析和人工确认建议，绝不能声称已直接下发硬件命令。"
            "如果数据来源为 SIM，必须明确标注为模拟数据，不可描述为板端实测。"
        )
        user_prompt = (
            f"数据来源：{src}\n"
            f"调度状态：{json.dumps(telemetry, ensure_ascii=False)}\n"
            f"数据库证据：{ev['summary_text']}\n"
            f"用户提问：{prompt}"
        )
        reply, used_model = self.call_deepseek(sys_prompt, user_prompt)
        if reply:
            return {"mode": "deepseek", "model": used_model, "evidence": ev, "reply": reply}
        return {"mode": "fallback", "model": "local-rules", "evidence": ev, "reply": ""}

    def chat(self, payload: dict[str, Any], repository) -> dict[str, Any]:
        ev = self.gather_evidence(repository)
        prompt = str(payload.get("prompt") or "").strip()[:1200]
        persona = str(payload.get("persona") or "warm")
        style_map = {
            "warm": "温暖伙伴风格，简洁友善",
            "witty": "毒舌极客风格，犀利直接",
            "precision": "严谨科研风格，以证据说话",
        }
        sys_prompt = (
            f"你是 OwlBot 智能实验助手，风格：{style_map.get(persona, style_map['warm'])}。"
            "所有涉及云台运动或硬件执行的建议必须提醒人工确认，禁止假装已执行。"
        )
        user_prompt = f"数据库证据：{ev['summary_text']}\n用户输入：{prompt}"
        reply, used_model = self.call_deepseek(sys_prompt, user_prompt)
        if reply:
            return {"mode": "deepseek", "model": used_model, "evidence": ev, "reply": reply, "council": []}
        return {"mode": "fallback", "model": "local-rules", "evidence": ev, "reply": "", "council": []}

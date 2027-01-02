"""DeepSeek HTTPS proxy with fixed base URL, runtime/env key, and SQLite evidence."""
from __future__ import annotations

import json
import os
import time
import urllib.error
import urllib.request
from typing import Any

DEEPSEEK_BASE_URL = "https://api.deepseek.com"
ALLOWED_MODELS = frozenset({"deepseek-chat", "deepseek-reasoner"})


def _mask_key(key: str) -> str:
    if not key:
        return ""
    if len(key) <= 8:
        return "****"
    return f"{key[:3]}****{key[-4:]}"


class AssistantService:
    def __init__(self, http_opener=None) -> None:
        env_key = os.getenv("DEEPSEEK_API_KEY", "").strip()
        env_model = os.getenv("DEEPSEEK_MODEL", "deepseek-chat").strip()
        self._api_key = env_key
        self._source = "env" if env_key else "none"
        self._model = env_model if env_model in ALLOWED_MODELS else "deepseek-chat"
        self._http_opener = http_opener or urllib.request.urlopen

    def get_status(self) -> dict[str, Any]:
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
        if clear:
            self._api_key = ""
            self._source = "none"
        elif api_key is not None:
            cleaned = api_key.strip()
            if not cleaned:
                raise ValueError("API Key 不能为空")
            self._api_key = cleaned
            self._source = "runtime"
        if model is not None:
            cleaned_model = model.strip()
            if cleaned_model not in ALLOWED_MODELS:
                raise ValueError(f"不支持的模型：{cleaned_model}")
            self._model = cleaned_model
        return self.get_status()

    def test_connection(self) -> dict[str, Any]:
        if not self._api_key:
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
                "Authorization": f"Bearer {self._api_key}",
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
                "detail": f"DeepSeek 返回 HTTP {exc.code}，请核对 API Key 是否有效。",
            }
        except Exception as exc:
            latency_ms = int((time.monotonic() - t0) * 1000)
            return {
                "ok": False,
                "status_code": 0,
                "latency_ms": latency_ms,
                "detail": f"连接失败：{exc}",
            }

    def gather_evidence(self, repository) -> dict[str, Any]:
        if repository is None:
            return {"device_count": 0, "event_count": 0, "evidence_ids": [], "summary_text": "无数据库上下文"}
        try:
            devices = repository.devices()
        except Exception:
            devices = []
        try:
            rows = repository.events_after(0, 20)
        except Exception:
            rows = []
        evidence_ids = [int(r["event_id"]) for r in rows if "event_id" in r][-10:]
        summary = f"已登记设备 {len(devices)} 台，最近遥测事件 {len(rows)} 条"
        if evidence_ids:
            summary += f"（证据事件 ID: {evidence_ids[0]}..{evidence_ids[-1]}）"
        return {
            "device_count": len(devices),
            "event_count": len(rows),
            "evidence_ids": evidence_ids,
            "summary_text": summary,
        }

    def call_deepseek(self, system_prompt: str, user_prompt: str) -> str | None:
        if not self._api_key:
            return None
        body = json.dumps(
            {
                "model": self._model,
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
                "Authorization": f"Bearer {self._api_key}",
                "Content-Type": "application/json",
                "Accept": "application/json",
            },
        )
        try:
            with self._http_opener(req, timeout=15) as resp:
                data = json.loads(resp.read().decode("utf-8"))
                content = data["choices"][0]["message"]["content"]
                return str(content).strip() if content else None
        except Exception:
            return None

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
        reply = self.call_deepseek(sys_prompt, user_prompt)
        if reply:
            return {"mode": "deepseek", "model": self._model, "evidence": ev, "reply": reply}
        return {"mode": "fallback", "model": "local-rules", "evidence": ev, "reply": ""}

    def scheduler_agent(self, payload: dict[str, Any], repository) -> dict[str, Any]:
        ev = self.gather_evidence(repository)
        prompt = str(payload.get("prompt") or "").strip()[:800]
        telemetry = payload.get("telemetry") or {}
        sys_prompt = (
            "你是 OwlLAB ADS v2 (EDF-VD) 调度诊断助手。"
            "只能提供只读分析和人工确认建议，绝不能声称已直接下发硬件命令。"
        )
        user_prompt = (
            f"调度状态：{json.dumps(telemetry, ensure_ascii=False)}\n"
            f"数据库证据：{ev['summary_text']}\n"
            f"用户提问：{prompt}"
        )
        reply = self.call_deepseek(sys_prompt, user_prompt)
        if reply:
            return {"mode": "deepseek", "model": self._model, "evidence": ev, "reply": reply}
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
        reply = self.call_deepseek(sys_prompt, user_prompt)
        if reply:
            return {"mode": "deepseek", "model": self._model, "evidence": ev, "reply": reply, "council": []}
        return {"mode": "fallback", "model": "local-rules", "evidence": ev, "reply": "", "council": []}

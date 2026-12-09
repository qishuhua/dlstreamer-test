from __future__ import annotations

import base64
import hashlib
import hmac
import json
import logging
import queue
import threading
import time
import urllib.error
import urllib.request
from dataclasses import dataclass

from app.presence import PresenceEvent

LOG = logging.getLogger(__name__)


def generate_sign(timestamp: str, secret: str) -> str:
    """Generate the Feishu custom-bot signature from timestamp and secret."""
    string_to_sign = f"{timestamp}\n{secret}".encode("utf-8")
    digest = hmac.new(string_to_sign, b"", hashlib.sha256).digest()
    return base64.b64encode(digest).decode("utf-8")


@dataclass(frozen=True)
class FeishuConfig:
    webhook_url: str
    secret: str = ""
    timeout_seconds: float = 8.0
    max_retries: int = 3


class FeishuNotifier:
    """Send alerts on a background thread so webhook latency never blocks video."""

    def __init__(self, config: FeishuConfig) -> None:
        self.config = config
        self._queue: queue.Queue[PresenceEvent | None] = queue.Queue(maxsize=32)
        self._thread: threading.Thread | None = None
        if config.webhook_url:
            self._thread = threading.Thread(target=self._run, name="feishu-notifier", daemon=True)
            self._thread.start()
        else:
            LOG.warning("FEISHU_WEBHOOK_URL is empty; detection will run without Feishu alerts")

    def submit(self, event: PresenceEvent) -> None:
        if not self._thread:
            return
        try:
            self._queue.put_nowait(event)
        except queue.Full:
            LOG.error("Feishu alert queue is full; dropping one alert")

    def close(self) -> None:
        if not self._thread:
            return
        try:
            self._queue.put(None, timeout=1.0)
            self._thread.join(timeout=5.0)
        except queue.Full:
            LOG.warning("Feishu queue did not drain before shutdown")

    def _run(self) -> None:
        while True:
            event = self._queue.get()
            try:
                if event is None:
                    return
                self._send_with_retry(event)
            finally:
                self._queue.task_done()

    def _send_with_retry(self, event: PresenceEvent) -> None:
        for attempt in range(1, self.config.max_retries + 1):
            try:
                self._send(event)
                LOG.info("Feishu alert sent: source=%s faces=%d", event.source_name, event.face_count)
                return
            except Exception as exc:
                if attempt >= self.config.max_retries:
                    LOG.error("Feishu alert failed after %d attempts: %s", attempt, exc)
                    return
                delay = min(2 ** (attempt - 1), 8)
                LOG.warning("Feishu alert attempt %d failed: %s; retrying in %ss", attempt, exc, delay)
                time.sleep(delay)

    def _send(self, event: PresenceEvent) -> None:
        text = (
            "🚨 人脸出现告警\n"
            f"监控点：{event.source_name}\n"
            f"检测时间（UTC）：{event.detected_at}\n"
            f"人脸数量：{event.face_count}\n"
            f"最高置信度：{event.max_confidence:.1%}"
        )
        payload: dict[str, object] = {
            "msg_type": "text",
            "content": {"text": text},
        }

        if self.config.secret:
            timestamp = str(int(time.time()))
            payload["timestamp"] = timestamp
            payload["sign"] = generate_sign(timestamp, self.config.secret)

        body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
        request = urllib.request.Request(
            self.config.webhook_url,
            data=body,
            headers={"Content-Type": "application/json; charset=utf-8"},
            method="POST",
        )
        try:
            with urllib.request.urlopen(request, timeout=self.config.timeout_seconds) as response:
                response_body = response.read().decode("utf-8", errors="replace")
        except urllib.error.HTTPError as exc:
            detail = exc.read().decode("utf-8", errors="replace")
            raise RuntimeError(f"HTTP {exc.code}: {detail[:500]}") from exc

        try:
            result = json.loads(response_body) if response_body else {}
        except json.JSONDecodeError:
            result = {}
        code = result.get("code", result.get("StatusCode", 0)) if isinstance(result, dict) else 0
        if code not in (0, "0", None):
            message = result.get("msg", result.get("StatusMessage", "unknown error"))
            raise RuntimeError(f"Feishu webhook rejected alert: code={code}, message={message}")

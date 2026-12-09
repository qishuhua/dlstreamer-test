from __future__ import annotations

import json
import logging
import os
import signal
import subprocess
import threading
import time

from app.config import Config
from app.feishu import FeishuConfig, FeishuNotifier
from app.metadata import extract_face_detections
from app.pipeline import build_gst_command
from app.presence import PresenceTracker

LOG = logging.getLogger("face-alert")
STOP = threading.Event()
ACTIVE_PROCESS: subprocess.Popen[str] | None = None


def _configure_logging() -> None:
    level = os.getenv("LOG_LEVEL", "INFO").upper()
    logging.basicConfig(
        level=getattr(logging, level, logging.INFO),
        format="%(asctime)s %(levelname)s %(name)s: %(message)s",
    )


def _handle_signal(signum: int, _frame: object) -> None:
    LOG.info("Received signal %s; shutting down", signum)
    STOP.set()
    process = ACTIVE_PROCESS
    if process is not None and process.poll() is None:
        process.terminate()


def _parse_json_line(line: str) -> dict | None:
    line = line.strip()
    if not line:
        return None
    try:
        value = json.loads(line)
    except json.JSONDecodeError:
        LOG.debug("Ignoring non-JSON GStreamer output: %s", line[:200])
        return None
    return value if isinstance(value, dict) else None


def run() -> int:
    global ACTIVE_PROCESS
    _configure_logging()
    config = Config.from_env()

    if not config.model_path.is_file():
        raise FileNotFoundError(f"Face model not found: {config.model_path}")
    if not config.model_proc_path.is_file():
        raise FileNotFoundError(f"Model-proc file not found: {config.model_proc_path}")

    LOG.info(
        "Starting face-presence detection: source_type=%s source_name=%s device=%s threshold=%.2f",
        config.source_type,
        config.camera_name,
        config.inference_device,
        config.confidence_threshold,
    )
    if config.source_type == "webcam":
        LOG.info("Camera device: %s", config.camera_device)
    else:
        LOG.info("RTSP input configured (URL is intentionally omitted from logs)")

    notifier = FeishuNotifier(FeishuConfig(
        webhook_url=config.feishu_webhook_url,
        secret=config.feishu_webhook_secret,
    ))
    tracker = PresenceTracker(
        source_name=config.camera_name,
        confirm_frames=config.confirm_frames,
        rearm_absence_seconds=config.rearm_absence_seconds,
        cooldown_seconds=config.alert_cooldown_seconds,
    )

    command = build_gst_command(config)
    restart_delay = config.reconnect_initial_seconds

    try:
        while not STOP.is_set():
            LOG.info("Launching DL Streamer pipeline")
            try:
                ACTIVE_PROCESS = subprocess.Popen(
                    command,
                    stdout=subprocess.PIPE,
                    stderr=None,
                    text=True,
                    encoding="utf-8",
                    errors="replace",
                    bufsize=1,
                )
            except FileNotFoundError:
                LOG.exception("gst-launch-1.0 is not installed in the runtime image")
                return 2

            process = ACTIVE_PROCESS
            pipeline_started_at = time.monotonic()
            assert process.stdout is not None
            try:
                for line in process.stdout:
                    if STOP.is_set():
                        break
                    payload = _parse_json_line(line)
                    if payload is None:
                        continue
                    detections = extract_face_detections(payload, config.confidence_threshold)
                    event = tracker.update(detections)
                    if event is not None:
                        LOG.warning(
                            "Face appeared: count=%d max_confidence=%.3f",
                            event.face_count,
                            event.max_confidence,
                        )
                        notifier.submit(event)
            finally:
                if process.poll() is None:
                    process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=2)
                process.stdout.close()
                ACTIVE_PROCESS = None

            if STOP.is_set():
                break

            return_code = process.returncode
            if time.monotonic() - pipeline_started_at >= 60.0:
                restart_delay = config.reconnect_initial_seconds
            LOG.warning(
                "DL Streamer pipeline exited (code=%s); reconnecting in %.1fs",
                return_code,
                restart_delay,
            )
            STOP.wait(restart_delay)
            restart_delay = min(restart_delay * 2, config.reconnect_max_seconds)
    finally:
        notifier.close()

    LOG.info("Face-presence detector stopped")
    return 0


def main() -> None:
    signal.signal(signal.SIGINT, _handle_signal)
    signal.signal(signal.SIGTERM, _handle_signal)
    raise SystemExit(run())


if __name__ == "__main__":
    main()

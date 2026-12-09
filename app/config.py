from __future__ import annotations

import os
from dataclasses import dataclass
from pathlib import Path


@dataclass(frozen=True)
class Config:
    source_type: str
    rtsp_url: str
    camera_device: str
    camera_name: str
    inference_device: str
    confidence_threshold: float
    inference_interval: int
    confirm_frames: int
    rearm_absence_seconds: float
    alert_cooldown_seconds: float
    reconnect_initial_seconds: float
    reconnect_max_seconds: float
    feishu_webhook_url: str
    feishu_webhook_secret: str
    model_path: Path
    model_proc_path: Path

    @classmethod
    def from_env(cls) -> "Config":
        source_type = os.getenv("SOURCE_TYPE", "rtsp").strip().lower()
        if source_type not in {"rtsp", "webcam"}:
            raise ValueError("SOURCE_TYPE must be 'rtsp' or 'webcam'")

        rtsp_url = os.getenv("RTSP_URL", "").strip()
        if source_type == "rtsp" and not rtsp_url:
            raise ValueError("RTSP_URL is required when SOURCE_TYPE=rtsp")

        inference_device = os.getenv("INFERENCE_DEVICE", "CPU").strip().upper()
        if inference_device not in {"CPU", "GPU", "NPU", "AUTO"}:
            raise ValueError("INFERENCE_DEVICE must be CPU, GPU, NPU or AUTO")

        threshold = float(os.getenv("DETECTION_THRESHOLD", "0.60"))
        if not 0.0 <= threshold <= 1.0:
            raise ValueError("DETECTION_THRESHOLD must be between 0 and 1")

        initial = max(1.0, float(os.getenv("RECONNECT_INITIAL_SECONDS", "3")))
        maximum = max(initial, float(os.getenv("RECONNECT_MAX_SECONDS", "30")))

        app_dir = Path(__file__).resolve().parent.parent
        model_path = Path(os.getenv(
            "FACE_MODEL_PATH",
            "/opt/app/models/face-detection-retail-0004.xml",
        ))
        model_proc_path = Path(os.getenv(
            "FACE_MODEL_PROC_PATH",
            str(app_dir / "models" / "face-detection-retail-0004.json"),
        ))

        return cls(
            source_type=source_type,
            rtsp_url=rtsp_url,
            camera_device=os.getenv("CAMERA_DEVICE", "/dev/video0").strip(),
            camera_name=os.getenv("CAMERA_NAME", "摄像头").strip() or "摄像头",
            inference_device=inference_device,
            confidence_threshold=threshold,
            inference_interval=max(0, int(os.getenv("INFERENCE_INTERVAL", "0"))),
            confirm_frames=max(1, int(os.getenv("FACE_CONFIRM_FRAMES", "2"))),
            rearm_absence_seconds=max(0.0, float(os.getenv("REARM_ABSENCE_SECONDS", "3"))),
            alert_cooldown_seconds=max(0.0, float(os.getenv("ALERT_COOLDOWN_SECONDS", "30"))),
            reconnect_initial_seconds=initial,
            reconnect_max_seconds=maximum,
            feishu_webhook_url=os.getenv("FEISHU_WEBHOOK_URL", "").strip(),
            feishu_webhook_secret=os.getenv("FEISHU_WEBHOOK_SECRET", "").strip(),
            model_path=model_path,
            model_proc_path=model_proc_path,
        )

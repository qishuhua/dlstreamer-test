from __future__ import annotations

from app.config import Config


def build_gst_command(config: Config) -> list[str]:
    """Build argv for gst-launch without invoking a shell."""
    command = ["gst-launch-1.0", "-q"]

    if config.source_type == "webcam":
        command.extend([
            "v4l2src", f"device={config.camera_device}", "do-timestamp=true", "!",
            "decodebin3", "!",
        ])
    else:
        command.extend([
            "urisourcebin", f"uri={config.rtsp_url}", "buffer-size=4096", "!",
            "decodebin3", "!",
        ])

    command.extend([
        "videoconvert", "!", "video/x-raw,format=BGR", "!",
        "queue", "max-size-buffers=2", "leaky=downstream", "!",
        "gvadetect",
        f"model={config.model_path}",
        f"model-proc={config.model_proc_path}",
        f"device={config.inference_device}",
        f"threshold={config.confidence_threshold:.4f}",
    ])
    if config.inference_interval > 0:
        command.append(f"inference-interval={config.inference_interval}")

    command.extend([
        "!", "queue", "!",
        "gvametaconvert", "format=json", "add-empty-results=true", "!",
        "gvametapublish", "method=file", "file-format=json-lines", "file-path=stdout", "!",
        "fakesink", "sync=false",
    ])
    return command

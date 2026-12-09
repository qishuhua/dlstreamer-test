import unittest
from pathlib import Path

from app.config import Config
from app.pipeline import build_gst_command


def make_config(source_type: str) -> Config:
    return Config(
        source_type=source_type,
        rtsp_url="rtsp://127.0.0.1:554/stream",
        camera_device="/dev/video2",
        camera_name="test-camera",
        inference_device="CPU",
        confidence_threshold=0.6,
        inference_interval=1,
        confirm_frames=2,
        rearm_absence_seconds=3,
        alert_cooldown_seconds=30,
        reconnect_initial_seconds=3,
        reconnect_max_seconds=30,
        feishu_webhook_url="",
        feishu_webhook_secret="",
        model_path=Path("/models/face.xml"),
        model_proc_path=Path("/models/face.json"),
    )


class PipelineBuilderTests(unittest.TestCase):
    def test_rtsp_pipeline_uses_uri_source_and_json_lines(self):
        command = build_gst_command(make_config("rtsp"))
        self.assertIn("urisourcebin", command)
        self.assertIn("uri=rtsp://127.0.0.1:554/stream", command)
        self.assertIn("file-format=json-lines", command)
        self.assertIn("add-empty-results=true", command)
        self.assertIn("inference-interval=1", command)
        self.assertNotIn("v4l2src", command)

    def test_webcam_pipeline_uses_v4l2(self):
        command = build_gst_command(make_config("webcam"))
        self.assertIn("v4l2src", command)
        self.assertIn("device=/dev/video2", command)
        self.assertNotIn("urisourcebin", command)


if __name__ == "__main__":
    unittest.main()

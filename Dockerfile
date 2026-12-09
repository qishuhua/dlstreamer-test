# syntax=docker/dockerfile:1
# Intel DL Streamer runtime includes GStreamer, gvadetect and OpenVINO.
# Pin the base image for reproducible deployments; override DLSTREAMER_IMAGE
# when upgrading the DL Streamer runtime.
ARG DLSTREAMER_IMAGE=intel/dlstreamer:2026.2.0-ubuntu24
FROM ${DLSTREAMER_IMAGE}

ENV PYTHONUNBUFFERED=1 \
    GST_DEBUG=1 \
    FACE_MODEL_PATH=/opt/app/models/face-detection-retail-0004.xml \
    FACE_MODEL_PROC_PATH=/opt/app/models/face-detection-retail-0004.json

WORKDIR /opt/app

# Download the official Open Model Zoo FP16 IR model and verify its checksums.
RUN mkdir -p /opt/app/models && python3 - <<'PY'
import hashlib
import urllib.request
from pathlib import Path

base = "https://storage.openvinotoolkit.org/repositories/open_model_zoo/2023.0/models_bin/1/face-detection-retail-0004/FP16"
files = {
    "face-detection-retail-0004.xml": "a7f8d1d41998503c4f3cdd8c12275f04f1736e5142127edcb4c76c3e17188499390574095a5b2a9dd78d3d0f77d02034",
    "face-detection-retail-0004.bin": "394185d3e42c34d7f9d43229ec8f5755c07e19fd6469d23883e71707fdd8eb66d90cbd62248db90ff3ba1c94adac599b",
}
out = Path("/opt/app/models")
for name, expected in files.items():
    target = out / name
    urllib.request.urlretrieve(f"{base}/{name}", target)
    actual = hashlib.sha384(target.read_bytes()).hexdigest()
    if actual != expected:
        raise SystemExit(f"SHA256 mismatch for {name}: {actual}")
    print(f"Downloaded and verified {name}")
PY

COPY app/ /opt/app/app/
COPY models/face-detection-retail-0004.json /opt/app/models/face-detection-retail-0004.json

ENTRYPOINT ["python3", "-m", "app.main"]

# syntax=docker/dockerfile:1
# Intel DL Streamer runtime includes GStreamer, gvadetect and OpenVINO.
# Pin the base image for reproducible deployments; override DLSTREAMER_IMAGE
# when upgrading the DL Streamer runtime.
ARG DLSTREAMER_IMAGE=intel/dlstreamer:2026.2.0-ubuntu24
FROM ubuntu:24.04 AS builder
RUN apt-get update && apt-get install -y --no-install-recommends build-essential cmake pkg-config libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev libcurl4-openssl-dev libssl-dev nlohmann-json3-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt .
COPY src/ src/
COPY tests/core_test.cpp tests/core_test.cpp
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j2 && ctest --test-dir build --output-on-failure

FROM ${DLSTREAMER_IMAGE}
USER root
RUN apt-get update && apt-get install -y --no-install-recommends libcurl4t64 libssl3t64 && rm -rf /var/lib/apt/lists/*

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
        raise SystemExit(f"SHA384 mismatch for {name}: {actual}")
    print(f"Downloaded and verified {name}")
PY

COPY --from=builder /src/build/face-alert /opt/app/face-alert
COPY models/face-detection-retail-0004.json /opt/app/models/face-detection-retail-0004.json

ENV HOME=/tmp
USER 10001:10001
ENTRYPOINT ["/opt/app/face-alert"]

# syntax=docker/dockerfile:1
# Intel DL Streamer runtime includes GStreamer, gvadetect and OpenVINO.
# Pin the base image for reproducible deployments; bump the tag below
# when upgrading the DL Streamer runtime.
# TUNA apt mirror base URL. Benchmarked from the target network: TUNA/Huawei/USTC
# sustain large transfers while mirrors.aliyun.com throttles to 0.1MB/s and drops
# connections. Plain http keeps the base image certificate-free; apt still verifies
# packages via signed Release files. Override with --build-arg APT_MIRROR=<base-url>.
ARG APT_MIRROR=http://mirrors.tuna.tsinghua.edu.cn
FROM ubuntu:24.04 AS builder
# Re-declare to import the global ARG into this stage's RUN environment.
ARG APT_MIRROR
RUN sed -i "s|http://archive.ubuntu.com|${APT_MIRROR}|g; s|http://security.ubuntu.com|${APT_MIRROR}|g" /etc/apt/sources.list.d/ubuntu.sources \
    && apt-get update && apt-get install -y --no-install-recommends build-essential cmake pkg-config libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev libcurl4-openssl-dev libssl-dev nlohmann-json3-dev libsqlite3-dev python3 && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt .
COPY src/ src/
COPY tests/core_test.cpp tests/core_test.cpp
RUN cmake -S . -B build -DCMAKE_BUILD_TYPE=Release -DDLSTREAMER_SERVER=ON && cmake --build build -j2 && ctest --test-dir build --output-on-failure

FROM intel/dlstreamer:2026.2.0-ubuntu24
# libcurl4t64/libssl3t64/libsqlite3-0 are already present in the base image;
# the ldd check after the binary copy fails the build if anything is missing.
USER root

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

base = "https://storage.openvinotoolkit.org/repositories/open_model_zoo/2023.0/models_bin/1"
files = {
    "landmarks-regression-retail-0009.xml": "393eda465df2a886f7edd932e2f1cd6930ae91f85708f91b4cd60e411acfb86e9de9e083907901208e9e8af639846572",
    "landmarks-regression-retail-0009.bin": "0e6e830387f56783de313e0f7022b7808fd2e9e0b28b411a65608e2c1df0bcf939c65fb699fc51868df30232d6308515",
    "face-reidentification-retail-0095.xml": "689fb39e94bbd0d22cfeeb9292d0b91ac753424a7ee2c0555070e4038a00bfcaad473b47303012b9a393027dbad0dbce",
    "face-reidentification-retail-0095.bin": "6d51703e854509dafdab9dfc6b932136d301d95be6d52c9c23b5a4f5de1ffec80e8d38b87e0e9556ad36f0dded1588ed",
    "face-detection-retail-0004.xml": "a7f8d1d41998503c4f3cdd8c12275f04f1736e5142127edcb4c76c3e17188499390574095a5b2a9dd78d3d0f77d02034",
    "face-detection-retail-0004.bin": "394185d3e42c34d7f9d43229ec8f5755c07e19fd6469d23883e71707fdd8eb66d90cbd62248db90ff3ba1c94adac599b",
}
out = Path("/opt/app/models")
for name, expected in files.items():
    target = out / name
    urllib.request.urlretrieve(f"{base}/{name.rsplit(chr(46),1)[0]}/FP16/{name}", target)
    actual = hashlib.sha384(target.read_bytes()).hexdigest()
    if actual != expected:
        raise SystemExit(f"SHA384 mismatch for {name}: {actual}")
    print(f"Downloaded and verified {name}")
PY

COPY --from=builder /src/build/face-worker /opt/app/face-worker
COPY --from=builder /src/build/face-web /opt/app/face-web
RUN test -z "$(ldd /opt/app/face-worker /opt/app/face-web | grep 'not found')"
COPY models/*.json /opt/app/models/
COPY web/ /opt/app/web/
RUN mkdir -p /data && chown 10001:10001 /data && chmod 700 /data

ENV HOME=/tmp
USER 10001:10001
ENV FACE_WORKER_BINARY=/opt/app/face-worker FACE_WEB_DIR=/opt/app/web FACE_DATA_DIR=/data
ENTRYPOINT ["/opt/app/face-web"]

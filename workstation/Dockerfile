# syntax=docker/dockerfile:1
FROM ubuntu:24.04 AS builder
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake pkg-config libgstreamer1.0-dev libgstreamer-plugins-base1.0-dev \
    libeigen3-dev libopencv-core-dev && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY workstation/CMakeLists.txt workstation/CMakeLists.txt
COPY src/workstation/ src/workstation/
COPY third_party/httplib/ third_party/httplib/
COPY third_party/nlohmann/ third_party/nlohmann/
COPY third_party/sqlite/ third_party/sqlite/
COPY third_party/bytetrack/ third_party/bytetrack/
COPY tests/workstation*test.cpp tests/
RUN cmake -S workstation -B /build -DCMAKE_BUILD_TYPE=Release \
 && cmake --build /build -j2 && ctest --test-dir /build --output-on-failure

FROM intel/dlstreamer:2026.2.0-ubuntu24
USER root
COPY --from=builder /build/workstation-service /opt/workstation/workstation-service
COPY web/workstation/ /opt/workstation/web/
RUN mkdir -p /data /models && chown 10001:10001 /data && chmod 700 /data \
 && test -z "$(ldd /opt/workstation/workstation-service | grep 'not found')"
ENV HOME=/tmp GST_DEBUG=0 WORKSTATION_LISTEN=0.0.0.0
USER 10001:10001
EXPOSE 8080
ENTRYPOINT ["/opt/workstation/workstation-service"]

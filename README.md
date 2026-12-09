# DL Streamer Face Presence Alert (C++17)

单路 RTSP / Linux V4L2 摄像头的人脸出现检测与匿名短时目标追踪。**不进行身份识别、实名人脸库比对或跨摄像头身份关联。** 不保存或上传人脸照片。

## 实现

- C++17 原生 GStreamer API、appsink、DL Streamer JSON metadata；不映射视频像素给应用、不依赖 gst-launch 子进程。
- OpenVINO FP16 face-detection-retail-0004；DL Streamer gvadetect 完成模型前后处理，gvatrack short-term-imageless 完成匿名轨迹关联。
- libcurl 独立告警线程（有界队列、超时、重试、飞书签名）；无持久化告警队列，进程退出或队列满可能丢失未发送事件。
- 连续检测确认、场景消失重新布防、冷却时间、断流重连、元数据超时检测。
- 多阶段 Docker 构建，运行镜像不包含 C++ 编译工具。默认服务为 C++17，Python 旧版代码及单元测试已移除。

## 快速开始

```bash
git clone https://github.com/qishuhua/dlstreamer-test.git
cd dlstreamer-test
cp .env.example .env
```

编辑 .env（真实密钥不要提交）：

```dotenv
SOURCE_TYPE=rtsp
RTSP_URL=rtsp://user:password@192.168.1.100:554/Streaming/Channels/101
INFERENCE_DEVICE=CPU
FEISHU_WEBHOOK_URL=https://open.feishu.cn/open-apis/bot/v2/hook/your-webhook
FEISHU_WEBHOOK_SECRET=
```

```bash
docker compose up -d --build
docker compose logs -f face-alert
```

## 本机 USB 摄像头（Linux）

设置 SOURCE_TYPE=webcam 和 CAMERA_DEVICE=/dev/video0。

```bash
VIDEO_GID=$(stat -c '%g' /dev/video0) docker compose -f compose.yaml -f compose.webcam.yaml up -d --build
```

Windows/macOS Docker Desktop 推荐先将摄像头转发为 RTSP。

## Intel GPU

默认兼容路径使用系统内存 BGR，OpenVINO GPU 推理：

```bash
RENDER_GID=$(stat -c '%g' /dev/dri/renderD128) docker compose -f compose.yaml -f compose.intel-gpu.yaml up -d --build
```

Intel VA 硬解 + GPU Surface Sharing（实验性，需要真实 Intel GPU、VA 驱动验证）：

```dotenv
SOURCE_TYPE=rtsp
INFERENCE_DEVICE=GPU
DECODE_BACKEND=va
RTSP_CODEC=h264
PREPROCESS_BACKEND=va-surface-sharing
```

H.265 设 RTSP_CODEC=h265。此模式使用 vah264dec/vah265dec、VAMemory NV12，绕开 CPU BGR 转换；具体零拷贝效果取决于驱动、硬件和协商结果。遇到协商问题可恢复 DECODE_BACKEND=auto、PREPROCESS_BACKEND=auto。前后处理不自定义 OpenCL kernel，优先使用 DL Streamer/OpenVINO 后端。NPU 覆盖文件仍可用，但需要相应驱动及模型兼容性实测。NVIDIA GPU 不等于 OpenVINO GPU。

## 参数

| 参数 | 默认 | 说明 |
|---|---|---|
| SOURCE_TYPE | rtsp | rtsp / webcam |
| INFERENCE_DEVICE | CPU | CPU / GPU / NPU / AUTO |
| DECODE_BACKEND | auto | auto / va（RTSP） |
| PREPROCESS_BACKEND | auto | auto / ie / opencv / va / va-surface-sharing |
| RTSP_CODEC | h264 | VA 硬解模式下 h264 / h265 |
| RTSP_LATENCY_MS | 200 | RTSP jitter buffer |
| ENABLE_TRACKING | 1 | 匿名短时追踪 |
| INFERENCE_INTERVAL | 1 | 每 N 帧推理；0 兼容旧配置，N>1 需开启追踪 |
| DETECTION_THRESHOLD | 0.60 | 检测置信度 |
| FACE_CONFIRM_FRAMES | 2 | 连续有目标的元数据帧数 |
| REARM_ABSENCE_SECONDS | 3 | 持续无人脸后重新布防 |
| ALERT_COOLDOWN_SECONDS | 30 | 告警最短间隔 |
| FRAME_TIMEOUT_SECONDS | 30 | 无有效元数据的重连阈值 |
| RECONNECT_INITIAL_SECONDS | 3 | 初始重连延迟 |
| RECONNECT_MAX_SECONDS | 30 | 最大重连延迟 |

检测置信度表示模型认为某个区域是人脸的程度，不表示该人是谁。gvatrack 的临时轨迹不代表真实人员身份，应用层目前不消费 track ID。告警是监控点级事件，不是每个 track ID 的独立告警；同一画面持续有人脸时只发一次。跳帧时追踪元数据可能不携带置信度，建议先保持 INFERENCE_INTERVAL=1。飞书只发送监控点、UTC 时间、数量和置信度。断流不视为人脸消失。

## 测试

```bash
docker build -t dlstreamer-face-alert:local .
docker run --rm dlstreamer-face-alert:local --smoke-test
```

构建中运行 C++ 单元测试；smoke test 使用 8 帧合成视频实际加载模型并读取 JSON metadata，不能替代真实人脸正样本、摄像头、GPU/NPU 或飞书联调。

## 参考

- https://docs.openedgeplatform.intel.com/2026.2/edge-ai-libraries/dlstreamer/dev_guide/performance_guide.html
- https://docs.openvino.ai/2023.3/omz_models_model_face_detection_retail_0004.html

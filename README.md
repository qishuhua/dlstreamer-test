# DL Streamer Face Presence Alert

基于 Intel DL Streamer、GStreamer 和 OpenVINO 的实时人脸出现检测服务。支持 Linux 本机摄像头（V4L2）或 RTSP 视频流；检测到人脸后通过飞书自定义机器人发送告警。

> 本项目只判断画面中是否出现人脸，不进行身份识别、人脸比对或人员身份推断。

## 功能

- **视频输入**：RTSP（H.264/H.265 等由 GStreamer 自动解码）或 Linux `/dev/videoN` 摄像头。
- **模型推理**：Open Model Zoo `face-detection-retail-0004`，FP16 OpenVINO IR。
- **推理设备**：CPU 默认；有兼容 Intel GPU/NPU 驱动时可切换 GPU/NPU。
- **事件去重**：连续帧确认人脸出现；持续有人脸时只告警一次；连续一段时间无人脸后重新布防。
- **告警可靠性**：独立线程发送飞书消息，失败重试；支持飞书机器人签名密钥。
- **断流恢复**：GStreamer pipeline 退出后自动退避重连。
- **Docker 部署**：模型在镜像构建时下载并校验 SHA384，不需要额外手动下载模型。

## 目录结构

```text
.
├── app/
│   ├── config.py       # 环境变量和配置校验
│   ├── feishu.py       # 飞书机器人、签名、异步发送和重试
│   ├── main.py         # 主循环、pipeline 进程管理和断流重连
│   ├── metadata.py     # DL Streamer JSON 检测结果解析
│   ├── pipeline.py     # GStreamer pipeline 构建
│   └── presence.py     # 人脸出现/消失状态机
├── models/
│   └── face-detection-retail-0004.json
├── tests/
├── Dockerfile
├── compose.yaml
├── compose.webcam.yaml
├── compose.intel-gpu.yaml
├── compose.intel-npu.yaml
└── .env.example
```

## 1. 配置飞书机器人

1. 在飞书群中添加自定义机器人。
2. 复制机器人 Webhook 地址。
3. 如果机器人启用了签名校验，同时复制签名密钥。
4. 复制配置文件并修改：

```bash
cp .env.example .env
```

至少填写：

```dotenv
SOURCE_TYPE=rtsp
RTSP_URL=rtsp://username:password@192.168.1.100:554/Streaming/Channels/101
CAMERA_NAME=仓库入口摄像头
FEISHU_WEBHOOK_URL=https://open.feishu.cn/open-apis/bot/v2/hook/xxxxxxxx
FEISHU_WEBHOOK_SECRET=
```

`.env` 已加入 `.gitignore`，不要把真实 Webhook 或签名密钥提交到 Git。

## 2. RTSP 部署（默认）

需要 Linux Docker Engine 或 Docker Desktop。RTSP 模式不需要映射摄像头设备：

```bash
docker compose -f compose.yaml up -d --build
```

查看运行日志：

```bash
docker compose -f compose.yaml logs -f face-alert
```

停止：

```bash
docker compose -f compose.yaml down
```

## 3. 本机摄像头部署

本机摄像头模式通过 Linux V4L2 设备访问。先在宿主机确认设备：

```bash
ls -l /dev/video*
```

修改 `.env`：

```dotenv
SOURCE_TYPE=webcam
CAMERA_DEVICE=/dev/video0
CAMERA_NAME=本机USB摄像头
```

启动时额外加载摄像头设备映射：

```bash
VIDEO_GID=$(stat -c '%g' /dev/video0) \\
docker compose -f compose.yaml -f compose.webcam.yaml up -d --build
```

**注意：** Docker Desktop for Windows/macOS 通常不能像 Linux Docker Engine 一样直接把宿主机 USB 摄像头映射成 `/dev/video0`。这两类环境建议将摄像头通过 OBS、go2rtc 等转成 RTSP，再使用 RTSP 模式。Linux 宿主机可直接映射 V4L2 设备。

## 4. Intel GPU 推理（可选）

需要宿主机已安装兼容的 Intel GPU 驱动和容器设备访问配置。修改 `.env` 后运行：

```dotenv
SOURCE_TYPE=rtsp
INFERENCE_DEVICE=GPU
```

```bash
RENDER_GID=$(stat -c '%g' /dev/dri/renderD128) \\
docker compose -f compose.yaml -f compose.intel-gpu.yaml up -d --build
```

没有可用 Intel GPU/NPU 时使用默认 `CPU`。本项目的 DL Streamer/OpenVINO GPU 路径指 Intel GPU，不是 NVIDIA CUDA GPU。\n\nIntel NPU 可使用以下覆盖文件（宿主机需要已安装并配置 NPU 驱动）：\n\n```bash\nACCEL_GID=$(stat -c '%g' /dev/accel/accel0) \\\ndocker compose -f compose.yaml -f compose.intel-npu.yaml up -d --build\n```

## 5. 主要参数

| 环境变量 | 默认值 | 说明 |
|---|---:|---|
| `SOURCE_TYPE` | `rtsp` | `rtsp` 或 `webcam` |
| `RTSP_URL` | 空 | RTSP 地址，RTSP 模式必填 |
| `CAMERA_DEVICE` | `/dev/video0` | V4L2 摄像头设备 |
| `CAMERA_NAME` | `摄像头` | 告警中展示的监控点名称 |
| `INFERENCE_DEVICE` | `CPU` | `CPU`、`GPU`、`NPU` 或 `AUTO` |
| `DETECTION_THRESHOLD` | `0.60` | 人脸置信度阈值，范围 0～1 |
| `INFERENCE_INTERVAL` | `0` | 0 表示每帧推理；1 表示隔帧推理 |
| `FACE_CONFIRM_FRAMES` | `2` | 连续多少帧检测到人脸才触发告警 |
| `REARM_ABSENCE_SECONDS` | `3` | 连续无人脸多久后重新布防 |
| `ALERT_COOLDOWN_SECONDS` | `30` | 两次告警的最小间隔；0 表示不限制 |
| `FEISHU_WEBHOOK_URL` | 空 | 飞书自定义机器人 Webhook |
| `FEISHU_WEBHOOK_SECRET` | 空 | 飞书签名密钥，可选 |
| `RECONNECT_INITIAL_SECONDS` | `3` | 断流后首次重连等待时间 |
| `RECONNECT_MAX_SECONDS` | `30` | 最大重连等待时间 |

## 6. 告警行为

默认需要连续 2 帧达到置信度阈值才确认出现，避免单帧误检。确认出现后发送一条飞书告警；持续有人脸时不重复发送。连续 3 秒没有检测到人脸后重新布防，下一次出现可以再次告警。两次告警默认至少间隔 30 秒，可通过 `ALERT_COOLDOWN_SECONDS=0` 关闭冷却限制。

飞书告警内容包括监控点、UTC 检测时间、人脸数量和最高置信度，不上传或保存人脸图像。

## 7. 本地单元测试

测试只依赖 Python 标准库，不需要摄像头、模型或飞书凭据：

```bash
python3 -m unittest discover -s tests -v
```

## 8. 排障

确认 DL Streamer 插件存在：

```bash
docker compose exec face-alert gst-inspect-1.0 gvadetect
docker compose exec face-alert gst-inspect-1.0 gvametaconvert
docker compose exec face-alert gst-inspect-1.0 gvametapublish
```

常见问题：

- **RTSP 无法连接**：先用 `ffprobe` 或 VLC 验证 URL、账号、密码及网络连通性；检查容器是否能访问摄像机网段。
- **摄像头设备不存在**：确认宿主机 `/dev/video0` 存在，并使用 `compose.webcam.yaml` 映射。
- **GPU 初始化失败**：先将 `INFERENCE_DEVICE` 改为 `CPU` 验证模型和视频链路，再检查 Intel GPU 驱动与 `/dev/dri` 权限。
- **没有飞书消息**：确认 Webhook 可从容器访问，检查机器人安全设置及签名密钥；日志中会记录 HTTP 状态和机器人返回错误。
- **误检或漏检**：调整 `DETECTION_THRESHOLD`；提高阈值可减少误检，降低阈值有助于检测较小或较远的人脸，但也可能增加误检。

## 模型与运行时来源

- DL Streamer runtime：`intel/dlstreamer:2026.2.0-ubuntu24`
- Face detector：Open Model Zoo `face-detection-retail-0004` FP16 IR
- 模型输入：`1x3x300x300`，预期 BGR 图像
- 模型输出：`1x1x200x7`，每个检测包含置信度和归一化边界框

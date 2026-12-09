# DL Streamer 单摄像机人脸识别告警

C++17 / GStreamer / Intel DL Streamer / OpenVINO 视频识别，Python 标准库管理服务与 HTML/CSS/JS 网页。支持已授权人员照片登记、单路 RTSP 接入、文字飞书告警。

## 部署

```bash
git clone https://github.com/qishuhua/dlstreamer-test.git
cd dlstreamer-test
cp .env.example .env
# 编辑 .env，设置至少 12 位的唯一 ADMIN_PASSWORD
docker compose up -d --build
docker compose logs -f face-alert
```

本机浏览器打开 http://127.0.0.1:8080 ，使用 ADMIN_USER / ADMIN_PASSWORD 登录。

远程 Linux 宿主机建议使用 SSH 隧道访问：
```bash
ssh -L 8080:127.0.0.1:8080 user@server
```
默认仅绑定宿主机回环地址。若需多人访问，应在可信内网部署 HTTPS 反向代理；不要直接暴露 HTTP Basic 管理端口到公网。数据库未进行应用层加密，生产部署应保护磁盘、备份及 Docker 权限。

## 网页操作

1. 登记人员 ID、姓名、单张清晰人脸照片（JPEG/PNG，最多 8 MB）。同一 ID 可多次登记多张照片。
2. 配置摄像机名称与 RTSP 地址。
3. 配置飞书自定义机器人 Webhook 及可选签名密钥，发送测试消息。
4. 启动识别服务。摄像机画面中识别到图库任意已登记人员后才发送文字告警，陌生人及无有效特征的画面不告警。
5. 支持停止识别及删除人员全部模板。配置/图库修改会重启识别进程；重启后告警状态重新计时。

## 推理

- face-detection-retail-0004：检测框。
- landmarks-regression-retail-0009：五点关键点。
- face-reidentification-retail-0095：对齐后 256 维特征。
- L2 归一化 + 余弦相似度 Top-1，按人员模板最大值计算；Top-1 与 Top-2 分差不足时拒绝。
- 每人员独立连续帧确认及冷却，默认连续 2 帧、离开 3 秒重新布防、最短 30 秒间隔。
- 飞书文本包含 ID、姓名、摄像机、UTC 时间及余弦分数；不上传照片、视频或特征。
- SQLite 持久化图库和配置，原始照片仅在登记时临时落盘。删除人员后重新加载图库。图库使用需获得明确授权并设置保留期限。

阈值 0.65、分差 0.05 是初始值，不是实际误识率保证；上线前使用授权验证集校准。无活体检测，不能用于高风险身份认证。不要依据单次模型结果作出重大决定。

## Intel GPU

```bash
RENDER_GID=$(stat -c '%g' /dev/dri/renderD128) docker compose -f compose.yaml -f compose.intel-gpu.yaml up -d --build
```

可在 .env 配置 RECOGNITION_DEVICE=GPU（Intel GPU）以及 DECODE_BACKEND=va、RTSP_CODEC=h264/h265、PREPROCESS_BACKEND=va-surface-sharing。当前五点仿射对齐使用 OpenCV 后端，因此不保证全链路 GPU 零拷贝。GPU/VA/NPU 路径必须实机验证。

## 测试

```bash
docker build -t face-alert:test .
docker run --rm face-alert:test --smoke-test
```

构建时执行 C++ 单元测试，CI 验证 Docker、合成视频管线、网页 API。合成视频测试不代表真实人脸登记和识别准确率已验证。

## 数据与范围

单个服务只运行一路识别进程，不支持多摄像机。网页当前支持 RTSP，原有 C++ V4L2 路径保留，USB 摄像机网页接入后续扩展。Python 仅负责管理 HTTP、配置及子进程生命周期；不负责视频推理。Webhook 密钥、RTSP 账号密码、人员特征位于本地 Docker volume face-data。不要把真实照片或密钥提交到仓库。docker compose down -v 会删除数据库。

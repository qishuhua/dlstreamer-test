# DL Streamer 多摄像机人员识别告警

C++17 + GStreamer + Intel DL Streamer + OpenVINO 视频推理，Python 标准库提供轻量 Web 管理页。支持人员照片登记、最多 9 路 RTSP 并发、已登记人员身份匹配和飞书文字告警。

## 架构
- Web 管理服务：人员注册、摄像机 CRUD、飞书机器人配置、Worker 生命周期管理。
- C++ Worker：每路摄像机一个独立进程和 GStreamer Pipeline，独立重连、状态去重。
- SQLite：所有 Worker 共享同一个人员特征库；管理服务负责写入。
- 飞书：任一摄像机匹配到图库人员时发送文字消息，包含人员 ID/姓名、摄像机编号/名称、UTC 时间和相似度。

最多 9 路摄像机；每路一个进程会分别加载模型，GPU 显存/算力和 CPU 解码能力需要按实际硬件压测。同一人员在不同摄像机出现时，每路可分别告警。

## Docker 部署
```bash
git clone https://github.com/qishuhua/dlstreamer-test.git
cd dlstreamer-test
cp .env.example .env
```

编辑 .env，至少设置一个随机且唯一的 ADMIN_PASSWORD（不少于 12 位）。默认 Web 端口只绑定宿主机回环地址：
```bash
docker compose up -d --build
docker compose logs -f face-alert
```

浏览器打开 http://127.0.0.1:8080，使用 .env 中的账号密码登录。远程管理建议使用 SSH 隧道。不要将未加 TLS 的管理端口直接暴露到公网。

RTSP 地址、Webhook 和签名密钥保存在 /data/settings.db；特征向量保存在 /data/gallery.db。Docker named volume face-data 持久化数据。执行 docker compose down -v 会删除人员库和配置。

## 使用步骤
1. 在人员库输入唯一人员编号、姓名和一张清晰正脸照片，勾选已获授权后登记。同一人员编号可重复登记多张照片。
2. 在摄像机管理添加摄像机编号、名称和 RTSP 地址，最多 9 路，支持 rtsp:// 和 rtsps://。
3. 配置飞书自定义机器人 Webhook 和可选签名密钥，点击测试消息。
4. 点击启动全部启用摄像机。每路摄像机启动独立 C++ Worker。
5. 任一摄像机识别到已登记人员，连续帧确认后发送飞书文字告警；陌生人或匹配不确定时不告警。
6. 可单独停用/删除摄像机，或删除人员及其全部模板。

## 模型与识别
- face-detection-retail-0004：人脸检测。
- landmarks-regression-retail-0009：五点关键点。
- face-reidentification-retail-0095：对齐后 256 维特征向量。
- L2 归一化、余弦相似度、人员级 Top-1 / Top-2 分差拒识。
- 每个 Worker 对每个人员分别做连续帧确认、离开后重新布防和冷却。
- 默认相似度阈值 0.65、Top-1/Top-2 分差 0.05、连续 2 帧确认、离开 3 秒重新布防、冷却 30 秒。阈值只是初始值，必须使用授权验证集校准，分数不是身份概率。
- 当前不包含活体检测，无法抵御照片/屏幕重放，不应作为门禁或其他高风险身份认证的唯一依据。

## Intel GPU
```bash
RENDER_GID=$(stat -c '%g' /dev/dri/renderD128) docker compose -f compose.yaml -f compose.intel-gpu.yaml up -d --build
```

可配置 INFERENCE_DEVICE=GPU、RECOGNITION_DEVICE=GPU、DECODE_BACKEND=va。五点仿射对齐当前使用 OpenCV 后端，不承诺全链路零拷贝。先单路验证，再逐步增加到 9 路并观察显存、GPU 利用率、解码丢帧和告警延迟。

## 验证
```bash
docker compose build
docker compose up -d
docker compose logs -f face-alert
```

Docker 构建执行 C++ 单元测试与 Python Web 管理层测试。CI 合成视频 smoke test 只能验证基本 Pipeline/容器启动，不代表真实摄像机、真实人脸识别精度或 9 路吞吐已经实测。

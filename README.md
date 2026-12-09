# DL Streamer 单路人员识别告警

C++17 + GStreamer + Intel DL Streamer + OpenVINO 视频推理，Python 标准库提供轻量 Web 管理页面。当前版本专注单路 RTSP：人员照片登记、身份识别、告警去重和飞书机器人通知。

## 架构
- 一个 Python Web 管理进程：摄像机 RTSP 配置、人员登记、飞书配置和推理进程启停。
- 一个 C++ 推理进程：单路 RTSP 拉流、解码、人脸检测、关键点对齐、特征提取和身份匹配。
- SQLite：settings.db 保存摄像机/飞书配置；gallery.db 保存人员信息和 256 维特征模板。
- C++ Worker 异常退出时，Web 服务会自动拉起；RTSP 断流重连由 C++ Worker 自己处理。

## Docker 部署
```bash
git clone https://github.com/qishuhua/dlstreamer-test.git
cd dlstreamer-test
cp .env.example .env
```
编辑 .env，设置 ADMIN_USER 和 ADMIN_PASSWORD（密码为非空值即可，公网部署请使用强密码）：
```bash
docker compose up -d --build
docker compose logs -f face-alert
```
浏览器打开 http://127.0.0.1:8080，使用 .env 中的账号密码登录。远程管理建议使用 SSH 隧道，不要将未加 TLS 的管理端口直接暴露到公网。

数据保存在 Docker named volume face-data：/data/settings.db 保存 RTSP 地址、Webhook 和签名密钥；/data/gallery.db 保存人员特征。执行 docker compose down -v 会删除配置和人员库。

## 使用步骤
1. 在摄像机配置中填写摄像机名称和 RTSP 地址并保存。支持 rtsp:// 和 rtsps://，地址不会在页面回显。
2. 在人员特征库登记人员编号、姓名和清晰正脸照片；同一人员编号可登记多张照片。
3. 配置飞书自定义机器人 Webhook 和可选签名密钥，先发送测试消息。未配置 Webhook 时仍可启动本地推理，但不会发送飞书消息。
4. 点击启动推理。系统启动一个 C++ 进程处理这一路视频。
5. 识别到人员库中的身份，经过连续帧确认后发送飞书文字告警；陌生人或匹配不确定时不告警。
6. 点击停止推理即可结束 C++ Worker。服务重启后，如果此前处于运行状态，会自动恢复。

## 模型与识别
- face-detection-retail-0004：人脸检测。
- landmarks-regression-retail-0009：五点关键点。
- face-reidentification-retail-0095：对齐后 256 维特征向量。
- L2 归一化、余弦相似度、人员级 Top-1 / Top-2 分差拒识。
- 默认相似度阈值 0.65、Top-1/Top-2 分差 0.05、连续 2 帧确认、离开 3 秒重新布防、冷却 30 秒。阈值只是初始值，必须使用授权验证集校准，分数不是身份概率。
- 当前不包含活体检测，无法抵御照片/屏幕重放，不应作为门禁或其他高风险身份认证的唯一依据。

## Intel GPU
默认启用 Intel GPU 推理与 VAAPI 硬解码（INFERENCE_DEVICE/RECOGNITION_DEVICE=GPU、DECODE_BACKEND=va），/dev/dri 已在 compose.yaml 中直通，宿主机必须有 Intel 核显或独显：
```bash
RENDER_GID=$(stat -c '%g' /dev/dri/renderD128) docker compose up -d --build
```
RENDER_GID 是宿主机渲染设备组的 ID，容器内运行账号需要加入才能访问 /dev/dri/renderD128。排查链路时可临时回退 CPU（软解码 + CPU 推理）：
```bash
INFERENCE_DEVICE=CPU RECOGNITION_DEVICE=CPU DECODE_BACKEND=auto RENDER_GID=$(stat -c '%g' /dev/dri/renderD128) docker compose up -d
```
五点仿射对齐当前使用 OpenCV 后端，不承诺全链路零拷贝。NPU 机器仍通过 compose.intel-npu.yaml 叠加启用。

## 验证
```bash
docker compose build
docker compose up -d
docker compose logs -f face-alert
```
CI 会执行 C++ 单元测试、Python Web 管理层测试、容器内合成视频 Pipeline smoke test 和 Web API smoke test。这些测试不代表真实摄像机拉流、实际身份识别精度或硬件性能已经实测。

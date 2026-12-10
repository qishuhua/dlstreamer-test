# DL Streamer 单路人员识别告警

C++17 视频推理人员识别告警服务，提供轻量 Web 管理页面。**双形态部署**：

- **服务器（推荐）**：Docker + Intel DL Streamer（Linux）——容器化全硬件链路：VAAPI 硬解、OpenVINO GPU 推理、`gvadetect/gvatrack/gvaclassify/gvawatermark` 现成插件
- **本机 Windows（开发/验证）**：原生 C++17 直接 CMake 构建——OpenCV（RTSP 拉流+画框+JPEG）+ OpenVINO Windows 运行时（CPU/核显推理），无需 WSL2 与容器

## 架构
- 一个 C++ 服务进程：管理 Web（人员登记/编辑、摄像机配置、飞书配置、监控计划）+ 推理线程（RTSP 拉流、解码、人脸检测、追踪、特征提取、身份匹配），内置 MJPEG 图片流直播（`/stream.mjpg`，约 30fps）。
- SQLite：settings.db 保存摄像机/飞书配置和监控计划；gallery.db 保存人员信息和 256 维特征模板。
- 推理线程随"启用"开关与监控时段自动启停；RTSP 断流自动重连。

## Windows 本机构建与运行
前置：Windows 10+、Visual Studio 2022（含 C++ 工具集）、CMake、Python 3。

```powershell
powershell -ExecutionPolicy Bypass -File run_local.ps1
```

首次运行会自动完成：下载 OpenCV / OpenVINO / 模型文件（约 420MB，sha384 校验）→ 解压到 `third_party/` → CMake 构建 `build-win/Release/face-alert.exe`（默认 Iris Xe 核显推理，GPU 初始化失败自动回退 CPU）→ 启动管理服务 http://127.0.0.1:8080 。日常启动加 `-NoBuild` 跳过构建直接运行。

手动执行：

```powershell
python scripts\bootstrap_windows.py        # 仅引导依赖
cmake -S . -B build-win -G "Visual Studio 17 2022" -A x64
cmake --build build-win --config Release --target face-alert
$env:FACE_DATA_DIR="$PWD\data"; $env:INFERENCE_DEVICE="GPU"; $env:WEB_PORT="8080"
.\build-win\Release\face-alert.exe
```

## Docker 部署
```bash
git clone https://github.com/qishuhua/dlstreamer-test.git
cd dlstreamer-test
cp .env.example .env
```
无需登录账号密码，页面直接访问。服务默认只绑定本机回环地址，远程管理请使用 SSH 隧道，不要将未加 TLS 的管理端口直接暴露到公网。
```bash
docker compose up -d --build
docker compose logs -f face-alert
```
浏览器打开 http://127.0.0.1:8080。远程管理建议使用 SSH 隧道，不要将未加 TLS 的管理端口直接暴露到公网。

数据保存在 Docker named volume face-data：/data/settings.db 保存 RTSP 地址、Webhook 和签名密钥；/data/gallery.db 保存人员特征。执行 docker compose down -v 会删除配置和人员库。

## 使用步骤
1. 在摄像机配置中填写摄像机名称和 RTSP 地址并保存。支持 rtsp:// 和 rtsps://，地址会直接回显在页面上。
2. 在人员特征库登记人员编号、姓名和清晰正脸照片；同一人员编号可通过"添加人脸"追加多张照片，支持"改名"与删除单张人脸。
3. 在监控计划中配置开始/结束时间（留空为全天）与相同人员的通知间隔。
4. 配置飞书自定义机器人 Webhook 和可选签名密钥，先发送测试消息。未配置 Webhook 时仍可启动本地推理，但不会发送飞书消息。
5. 点击启动推理。识别到人员库中的身份，经过连续帧确认后发送飞书文字告警；陌生人或匹配不确定时不告警。
6. 点击停止推理即可结束推理线程。服务重启后，如果此前处于运行状态，会自动恢复。

## 模型与识别
- face-detection-retail-0004：人脸检测。
- landmarks-regression-retail-0009：五点关键点。
- face-reidentification-retail-0095：对齐后 256 维特征向量。
- L2 归一化、余弦相似度、人员级 Top-1 / Top-2 分差拒识。
- 默认相似度阈值 0.65、Top-1/Top-2 分差 0.05、连续 2 帧确认、离开 3 秒重新布防、冷却 30 秒。阈值只是初始值，必须使用授权验证集校准，分数不是身份概率。
- 当前不包含活体检测，无法抵御照片/屏幕重放，不应作为门禁或其他高风险身份认证的唯一依据。
- DL Streamer 2026.2 兼容性：推理元素固定使用 OpenCV 预处理后端；reid 模型 model-proc 已移除五点仿射对齐参数（该分支在此版本会崩溃），特征提取退化为裁剪+缩放，识别精度略受影响，换版本或升级运行时后可考虑恢复；特征张量按 256 维数据长度识别（2026.2 起元数据不再携带 model_name/format）。

## Intel GPU
默认启用 Intel GPU 推理与 VAAPI 硬解码（INFERENCE_DEVICE/RECOGNITION_DEVICE=GPU、DECODE_BACKEND=va），/dev/dri 已在 compose.yaml 中直通，宿主机必须有 Intel 核显或独显：
```bash
RENDER_GID=$(stat -c '%g' /dev/dri/renderD128) docker compose up -d --build
```
RENDER_GID 是宿主机渲染设备组的 ID，容器内运行账号需要加入才能访问 /dev/dri/renderD128。排查链路时可临时回退 CPU（软解码 + CPU 推理）：
```bash
INFERENCE_DEVICE=CPU RECOGNITION_DEVICE=CPU DECODE_BACKEND=auto RENDER_GID=$(stat -c '%g' /dev/dri/renderD128) docker compose up -d
```
NPU 机器仍通过 compose.intel-npu.yaml 叠加启用。

## 验证
```bash
docker compose build
docker compose up -d
docker compose logs -f face-alert
```
CI 会执行 C++ 单元测试、Python Web 管理层测试、容器内合成视频 Pipeline smoke test 和 Web API smoke test。这些测试不代表真实摄像机拉流、实际身份识别精度或硬件性能已经实测。

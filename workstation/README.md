# 匿名工位监测（P1 / P2）

独立于仓库原来的 Face Alert。一个固定 RTSP 摄像头覆盖多个工位，每个实例接一路摄像头；
需要多路时用不同 Compose 项目名、摄像头 ID 和宿主机端口分别启动。原人脸应用、安装包、人员配置
和飞书设置不变。工位应用不做身份识别，不使用人脸模型；不保存 Track ID、预览图片或视频，
也不会发送飞书告警。预览仅保留一张内存 JPEG。SQLite 记录工位配置和匿名事件，结束事件默认保留
30 天。RTSP 地址不通过 API 返回；独立 SQLite 数据卷含摄像头登录信息，请限制卷和备份的访问权限。
管理页默认仅绑定宿主机回环地址，没有远程用户认证，请勿直接对公网开放。

## 1. 本地演示，不需模型或摄像头

在仓库根目录执行（Windows 可用 Docker Desktop 的 Linux 容器模式，先用 CPU）：

```bash
mkdir -p workstation-models
WORKSTATION_DEMO=1 WORKSTATION_CAMERA_ID=demo-camera docker compose -p workstation-demo -f compose.workstation.yaml up -d --build
```

PowerShell 先执行 `$env:WORKSTATION_DEMO='1'; $env:WORKSTATION_CAMERA_ID='demo-camera'`，
再执行同一条 `docker compose -p workstation-demo -f compose.workstation.yaml up -d --build` 命令。
打开 <http://127.0.0.1:48081>。合成工位 A01 依次在岗、出现手机候选事件、离岗、返回；
每个周期末尾模拟断流。演示模式与真实摄像头请使用不同 Compose 项目卷。
不再使用演示服务时执行 `docker compose -p workstation-demo -f compose.workstation.yaml down`，
不加 `-v`，可保留演示配置。

## 2. 接真实摄像头

1. 在 `workstation-models/` 放入受信任的 `yolo11n.xml` 和同名 `.bin`。
   可使用 [Intel DL Streamer 官方模型转换工具](https://github.com/open-edge-platform/dlstreamer/blob/main/docs/user-guide/tutorial.md#23-download-the-ai-models)
   将 `yolo11n.pt@v8.4.0` 转成 OpenVINO IR（建议先用默认 FP32 或 FP16，不先量化），导出目录
   设为 `workstation-models`。选择带 DL Streamer 支持的后处理/模型元信息的 YOLO 检测模型。
   自定义模型可用 `WORKSTATION_MODEL` / `WORKSTATION_MODEL_PROC` 指定容器内路径；
   模型须输出 `person` 与 `cell phone`，未输出名称时只支持 COCO 的类别 ID。
   本仓库不分发模型权重；商业部署前请核对所选模型与权重的许可证。
2. 清除演示模式环境变量，停止演示容器以释放 48081，然后启动真实实例：

   ```bash
   docker compose -p workstation -f compose.workstation.yaml up -d --build
   docker compose -p workstation -f compose.workstation.yaml logs -f
   ```

   PowerShell 清除前面的环境设置可用 `Remove-Item Env:WORKSTATION_DEMO, Env:WORKSTATION_CAMERA_ID`。
3. 打开网页的「工位设置」，填写并保存 RTSP 地址。出画面后，在画面上逐点绘制各工位，
   给每个工位编号，点击「添加工位」，最后保存。默认用人体框下沿匹配 ROI；只拍到上半身时勾选「躯干中心」。
   视频预览和检测来自同一次 RTSP 拉流；预览与检测框有采样差异，不用于精确回放。
4. 到「实时工位」/「事件记录」确认：有人稳定 2 秒才进入在岗、连续无人 5 秒才确认离岗、
   重返原工位稳定 2 秒后结束离岗，轨迹 ID 改变也可以返回。断流及重叠/多人冲突不会被直接记为离岗；
   断流、进程重启会中断尚未结束的事件。现场摄像头按实际画面调阈值。

Linux 裸机的 Intel GPU 可选配，先检查设备和权限：

```bash
export RENDER_GID="$(stat -c '%g' /dev/dri/renderD128)"
docker compose -p workstation -f compose.workstation.yaml -f compose.workstation.gpu.yaml up -d --build
```

默认 CPU 不要求 `/dev/dri`。不要把 Linux 的 GPU 配置直接用于 Windows Docker Desktop。
推理或解码不可用时，页面显示连接/离线，不使用合成数据冒充真实画面。
摄像头必须可从容器网络访问；主机上的 `127.0.0.1` 并非容器里的本机。

## 行为与验收边界

- P1：DL Streamer / OpenVINO 检测，目标采样上限 5 FPS，ByteTrack 只跟踪人；画面采样不足或 RTT
  过长时不跨缺帧计时。工位状态与临时轨迹分别处理。
- P2：区分「检测到手机」「手机靠近人员」「疑似使用手机」。候选必须落在唯一人员躯干区域并连续达到
  默认 3 秒，不能证明拿着手机、正在操作或睡觉。手机贴近人体、经过工位、遮挡和光照需要真机标注验收。
- P3/P4 的 RTMPose、趴桌/疑似睡觉、飞书联动、日报和录像留证未启用。P1/P2 已提供本地 Web 和事件列表，
  可在现场有授权的前提下验收。不建议用疑似结果直接作人员考核。
- `GET /health` 是服务健康；`GET /api/state` 才反映摄像头状态。检查离岗、返回、手机候选和断流，
  并核对摄像头里真实画面，不能只看容器已启动。

核心逻辑不依赖摄像头或模型：

```bash
cmake -S workstation -B build/workstation-core -DWORKSTATION_CORE_ONLY=ON
cmake --build build/workstation-core
ctest --test-dir build/workstation-core --output-on-failure
```

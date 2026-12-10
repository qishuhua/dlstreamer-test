# 本机原生 Windows 运行脚本：按需引导依赖、构建 face-alert.exe 并启动服务
# 用法:
#   powershell -ExecutionPolicy Bypass -File run_local.ps1           # 首次：引导依赖 + 构建 + 启动
#   powershell -ExecutionPolicy Bypass -File run_local.ps1 -NoBuild  # 日常：直接启动
# 服务地址: http://127.0.0.1:8080
param([switch]$NoBuild)
$ErrorActionPreference="Stop"
$root=$PSScriptRoot

if(-not $NoBuild){
    if(-not (Test-Path "$root\third_party\opencv") -or
       -not (Test-Path "$root\third_party\openvino")){
        python "$root\scripts\bootstrap_windows.py"
        if($LASTEXITCODE -ne 0){ throw "依赖引导失败" }
    }
    cmake -S $root -B "$root\build-win" -G "Visual Studio 17 2022" -A x64
    if($LASTEXITCODE -ne 0){ throw "cmake configure failed" }
    cmake --build "$root\build-win" --config Release --target face-alert
    if($LASTEXITCODE -ne 0){ throw "cmake build failed" }
}
if(-not (Test-Path "$root\build-win\Release\face-alert.exe")){ throw "face-alert.exe 不存在，请先构建" }
New-Item -ItemType Directory -Force "$root\data" | Out-Null
$env:FACE_DATA_DIR="$root\data"
$env:FACE_WEB_DIR="$root\web"
# Iris Xe 核显推理；GPU 初始化失败时自动回退 CPU
$env:INFERENCE_DEVICE="GPU"
& "$root\build-win\Release\face-alert.exe"

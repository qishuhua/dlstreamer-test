# 本机原生 Windows 启动脚本：按需引导依赖、构建 face-alert.exe 并启动服务
# 用法:
#   powershell -ExecutionPolicy Bypass -File run_local.ps1           # 首次：引导依赖 + 构建 + 启动
#   powershell -ExecutionPolicy Bypass -File run_local.ps1 -NoBuild  # 日常：直接启动（秒开）
# 服务地址: http://127.0.0.1:48080
param([switch]$NoBuild)
$ErrorActionPreference = "Stop"
$root = $PSScriptRoot

# --- 定位 CMake：PATH → VS2022 自带 → 独立安装目录 ---
$cmakeExe = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmakeExe) {
    $cands = @("C:\Program Files\CMake\bin\cmake.exe") +
        (Get-ChildItem "C:\Program Files\Microsoft Visual Studio\2022\*\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe" -ErrorAction SilentlyContinue | Select-Object -ExpandProperty FullName)
    foreach ($c in $cands) {
        if (Test-Path $c) { $cmakeExe = $c; break }
    }
}
if (-not $cmakeExe) {
    throw "cmake 未找到。二选一：winget install Kitware.CMake；或在 VS Installer 中勾选'使用 C++ 的桌面开发'（自带 CMake）"
}

# --- 确认 VS C++ 工具集（编译 MSVC 版必需）---
$vswhere = "C:\Program Files (x86)\Microsoft Visual Studio\Installer\vswhere.exe"
if (Test-Path $vswhere) {
    $vs = & $vswhere -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if (-not $vs) {
        throw "VS2022 未安装 C++ 工具集：请在 VS Installer 勾选'使用 C++ 的桌面开发'"
    }
} else {
    throw "未找到 Visual Studio 2022。请安装并勾选'使用 C++ 的桌面开发'：winget install Microsoft.VisualStudio.2022.Community"
}

# --- Python（依赖引导脚本需要）---
if (-not (Get-Command python -ErrorAction SilentlyContinue)) {
    throw "python 未找到：winget install Python.Python.3.12"
}

if (-not $NoBuild) {
    if (-not (Test-Path "$root\third_party\opencv") -or
        -not (Test-Path "$root\third_party\openvino")) {
        python "$root\scripts\bootstrap_windows.py"
        if ($LASTEXITCODE -ne 0) { throw "依赖引导失败" }
    }
    & $cmakeExe -S $root -B "$root\build-win" -G "Visual Studio 17 2022" -A x64
    if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
    & $cmakeExe --build "$root\build-win" --config Release --target face-alert
    if ($LASTEXITCODE -ne 0) { throw "cmake build failed" }
}
if (-not (Test-Path "$root\build-win\Release\face-alert.exe")) {
    throw "face-alert.exe 不存在，请先构建"
}
New-Item -ItemType Directory -Force "$root\data" | Out-Null
$env:FACE_DATA_DIR = "$root\data"
$env:FACE_WEB_DIR = "$root\web"
# Iris Xe 核显推理；GPU 初始化失败时自动回退 CPU
$env:INFERENCE_DEVICE = "GPU"
& "$root\build-win\Release\face-alert.exe"

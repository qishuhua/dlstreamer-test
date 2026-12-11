# Windows 构建脚本：引导依赖 + CMake 配置 + 编译 Release 产物
# 用法:
#   powershell -ExecutionPolicy Bypass -File scripts\build_windows.ps1           # 构建
#   powershell -ExecutionPolicy Bypass -File scripts\build_windows.ps1 -Test      # 构建并运行单元测试
param([switch]$SkipBootstrap, [switch]$Test)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

if (-not $SkipBootstrap) {
    if (-not (Test-Path "$root\third_party\opencv") -or
        -not (Test-Path "$root\third_party\openvino")) {
        python "$root\scripts\bootstrap_windows.py"
        if ($LASTEXITCODE -ne 0) { throw "依赖引导失败" }
    }
}
if (-not (Test-Path "$root\build-win\CMakeCache.txt")) {
    cmake -S $root -B "$root\build-win" -G "Visual Studio 17 2022" -A x64
    if ($LASTEXITCODE -ne 0) { throw "cmake configure failed" }
}
cmake --build "$root\build-win" --config Release --target face-alert
if ($LASTEXITCODE -ne 0) { throw "cmake build failed" }
Write-Host "构建完成: $root\build-win\Release\face-alert.exe"

if ($Test) {
    cmake --build "$root\build-win" --config Release --target core-test
    if ($LASTEXITCODE -ne 0) { throw "core-test build failed" }
    & "$root\build-win\Release\core-test.exe"
    if ($LASTEXITCODE -ne 0) { throw "core-test failed" }
    Write-Host "单元测试通过"
}

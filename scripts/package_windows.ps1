# Windows 打包脚本：组装 staging 目录并编译 Inno Setup 安装包
# 用法:
#   powershell -ExecutionPolicy Bypass -File scripts\package_windows.ps1              # 构建 + 打包
#   powershell -ExecutionPolicy Bypass -File scripts\package_windows.ps1 -SkipBuild  # 跳过构建直接打包
param([switch]$SkipBuild)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$staging = "$root\dist\staging"

if (-not $SkipBuild) {
    & "$root\scripts\build_windows.ps1" -Test
    if ($LASTEXITCODE -ne 0) { throw "构建失败" }
}

# 1. 清空并重建 staging
if (Test-Path "$root\dist") {
    Remove-Item "$root\dist" -Recurse -Force
}
New-Item -ItemType Directory -Force $staging | Out-Null

# 2. 主程序与运行时 DLL（跳过调试版 TBB）
Copy-Item "$root\build-win\Release\face-alert.exe" $staging
Get-ChildItem "$root\build-win\Release\*.dll" |
    Where-Object { $_.Name -notmatch "_debug\.dll$" } |
    ForEach-Object { Copy-Item $_.FullName $staging }

# 3. Web 管理页面与推理模型（安装后位于 exe 同目录）
Copy-Item "$root\web" "$staging\web" -Recurse
Copy-Item "$root\models" "$staging\models" -Recurse
Remove-Item "$staging\web\__pycache__" -Recurse -Force -ErrorAction SilentlyContinue

# 4. VC 运行库随包携带（OpenCV/OpenVINO 的 DLL 依赖；exe 自身已 /MT 静态链接）
foreach ($name in @("msvcp140.dll", "vcruntime140.dll", "vcruntime140_1.dll")) {
    if (-not (Test-Path "$staging\$name")) {
        Copy-Item "$env:windir\System32\$name" $staging
    }
}

# 5. 定位 Inno Setup 编译器
$isccPath = ""
$iscc = Get-Command iscc -ErrorAction SilentlyContinue
if ($iscc) {
    $isccPath = $iscc.Source
}
if (-not $isccPath) {
    foreach ($p in @("$env:LOCALAPPDATA\Programs\Inno Setup 6\ISCC.exe", "$env:ProgramFiles(x86)\Inno Setup 6\ISCC.exe", "$env:ProgramFiles\Inno Setup 6\ISCC.exe")) {
        if (Test-Path $p) {
            $isccPath = $p
            break
        }
    }
}
if (-not $isccPath) {
    throw "未找到 Inno Setup 6，请先安装: winget install JRSoftware.InnoSetup"
}

# 6. 编译安装包
& $isccPath "/DSourceRoot=$root" "$root\installer\face-alert.iss"
if ($LASTEXITCODE -ne 0) { throw "Inno Setup 编译失败" }
Write-Host "安装包已生成: $root\dist\FaceAlertSetup-1.0.0-x64.exe"

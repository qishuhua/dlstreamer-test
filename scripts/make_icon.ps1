# 生成 assets\face-alert.ico（多尺寸：16/32/48/256），一次性的资产工具
# 用法: powershell -ExecutionPolicy Bypass -File scripts\make_icon.ps1
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
Add-Type -AssemblyName System.Drawing

# 用矩形+椭圆拼出圆角矩形（不依赖 GraphicsPath 对象）
function New-IconBitmap([int]$size) {
    $bmp = New-Object System.Drawing.Bitmap $size, $size
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $scale = $size / 256.0
    $g.ScaleTransform($scale, $scale)

    $bg = [System.Drawing.Color]::FromArgb(255, 22, 36, 61)
    $body = [System.Drawing.Color]::FromArgb(255, 242, 245, 250)
    $lens = [System.Drawing.Color]::FromArgb(255, 11, 21, 38)
    $alert = [System.Drawing.Color]::FromArgb(255, 229, 72, 77)
    $bgBrush = New-Object System.Drawing.SolidBrush $bg
    $bodyBrush = New-Object System.Drawing.SolidBrush $body
    $lensBrush = New-Object System.Drawing.SolidBrush $lens
    $alertBrush = New-Object System.Drawing.SolidBrush $alert

    # 深蓝圆角底板 (8,8,240,240,r=48)
    $g.FillRectangle($bgBrush, 56, 8, 144, 240)
    $g.FillRectangle($bgBrush, 8, 56, 240, 144)
    $g.FillEllipse($bgBrush, 8, 8, 96, 96)
    $g.FillEllipse($bgBrush, 144, 8, 96, 96)
    $g.FillEllipse($bgBrush, 8, 144, 96, 96)
    $g.FillEllipse($bgBrush, 144, 144, 96, 96)

    # 摄像机机身（白色圆角矩形 44,100,168,108,r=30）
    $g.FillRectangle($bodyBrush, 74, 100, 108, 108)
    $g.FillRectangle($bodyBrush, 44, 130, 168, 48)
    $g.FillEllipse($bodyBrush, 44, 100, 60, 60)
    $g.FillEllipse($bodyBrush, 152, 100, 60, 60)
    $g.FillEllipse($bodyBrush, 44, 148, 60, 60)
    $g.FillEllipse($bodyBrush, 152, 148, 60, 60)

    # 顶部提手
    $g.FillRectangle($bodyBrush, 112, 76, 32, 36)
    $g.FillEllipse($bodyBrush, 100, 68, 56, 40)

    # 镜头
    $g.FillEllipse($lensBrush, 88, 120, 80, 80)
    $g.FillEllipse($bgBrush, 104, 136, 48, 48)
    $g.FillEllipse($lensBrush, 112, 144, 32, 32)

    # 右上角告警红点
    $g.FillEllipse($alertBrush, 178, 38, 40, 40)

    $g.Dispose()
    return $bmp
}

# 把位图封装为 ICO 内的标准 DIB 条目（BITMAPINFOHEADER + XOR + AND 掩码）
# 注意：rc.exe 不支持 PNG 压缩条目，必须用 DIB 格式
function ConvertTo-IconDib([int]$size, $bmp) {
    $rect = New-Object System.Drawing.Rectangle 0, 0, $size, $size
    $format = [System.Drawing.Imaging.PixelFormat]::Format32bppArgb
    $lock = [System.Drawing.Imaging.ImageLockMode]::ReadOnly
    $data = $bmp.LockBits($rect, $lock, $format)
    $stride = $data.Stride
    $rowBytes = $size * 4
    $ms = New-Object System.IO.MemoryStream
    $bw = New-Object System.IO.BinaryWriter $ms
    $bw.Write([UInt32]40)             # BITMAPINFOHEADER 大小
    $bw.Write([Int32]$size)           # 宽
    $bw.Write([Int32]($size * 2))     # 高：XOR 与 AND 掩码合计
    $bw.Write([UInt16]1)              # 平面数
    $bw.Write([UInt16]32)             # 位深
    $bw.Write([UInt32]0)              # BI_RGB
    $bw.Write([UInt32]($rowBytes * $size))
    $bw.Write([Int32]0)               # X ppi
    $bw.Write([Int32]0)               # Y ppi
    $bw.Write([UInt32]0)              # 调色板
    $bw.Write([UInt32]0)              # 重要色数
    $row = New-Object byte[] $stride
    for ($y = $size - 1; $y -ge 0; $y--) {
        $src = [IntPtr]($data.Scan0.ToInt64() + $y * $stride)
        [System.Runtime.InteropServices.Marshal]::Copy($src, $row, 0, $stride)
        $bw.Write($row, 0, $rowBytes)
    }
    $maskRowBytes = [int][math]::Floor(($size + 31) / 32) * 4
    $mask = New-Object byte[] $maskRowBytes
    for ($y = 0; $y -lt $size; $y++) {
        $bw.Write($mask, 0, $maskRowBytes)
    }
    $bmp.UnlockBits($data)
    $bw.Flush()
    $bytes = $ms.ToArray()
    $bw.Dispose()
    $ms.Dispose()
    # 逗号包裹：阻止函数管道把 byte[] 拆成逐个字节输出
    return , $bytes
}

$sizes = @(16, 32, 48, 256)
$dibs = @{}
foreach ($s in $sizes) {
    $bmp = New-IconBitmap $s
    $dibs[$s] = ConvertTo-IconDib $s $bmp
    $bmp.Dispose()
}

New-Item -ItemType Directory -Force "$root\assets" | Out-Null
$outPath = "$root\assets\face-alert.ico"
$fs = [System.IO.File]::Create($outPath)
$w = New-Object System.IO.BinaryWriter $fs
$w.Write([UInt16]0)      # 保留字
$w.Write([UInt16]1)      # 类型：图标
$w.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count   # 目录项各 16 字节
foreach ($s in $sizes) {
    $bytes = $dibs[$s]
    $dim = [byte]$(if ($s -ge 255) { 0 } else { $s })
    $w.Write($dim)        # 宽（0 表示 256）
    $w.Write($dim)        # 高（0 表示 256）
    $w.Write([byte]0)     # 调色板数
    $w.Write([byte]0)     # 保留
    $w.Write([UInt16]1)   # 色彩平面
    $w.Write([UInt16]32)  # 位深
    $w.Write([UInt32]$bytes.Length)
    $w.Write([UInt32]$offset)
    $offset += $bytes.Length
}
foreach ($s in $sizes) {
    $w.Write([byte[]]$dibs[$s])
}
$w.Dispose()
$fs.Dispose()
Write-Host "图标已生成: $outPath"

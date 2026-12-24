# Converts the cat artwork in resources/ into pad-face bitmaps for the plugin.
#
#   Static PNGs  -> face_<name>.png              (single frame, center-cropped to the pad aspect)
#   Animated GIFs -> face_<name>.png             (sprite sheet, frames resampled to the editor tick)
#
# Each frame cell is 2x the on-screen pad cell (101x94) so the UI can downscale smoothly.
# Run from anywhere:  powershell -ExecutionPolicy Bypass -File tools\convert_pad_assets.ps1
param(
    [string]$ResourcesDir = (Join-Path $PSScriptRoot '..\resources')
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

# Keep in sync with source/editor.cpp (kFaceWidth, kFaceHeight, editor idle timer 50 ms).
$FaceW = 202
$FaceH = 188
$TickMs = 50

function Set-HighQuality($g) {
    $g.InterpolationMode  = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.PixelOffsetMode    = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.SmoothingMode      = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $g.CompositingQuality = [System.Drawing.Drawing2D.CompositingQuality]::HighQuality
    $g.CompositingMode    = [System.Drawing.Drawing2D.CompositingMode]::SourceOver
}

function Convert-StaticFace([string]$srcPath, [string]$dstPath) {
    $src = New-Object System.Drawing.Bitmap($srcPath)
    $srcAspect = $src.Width / $src.Height
    $dstAspect = $FaceW / $FaceH
    # Center-crop source to the pad aspect, then scale to the frame size.
    if ($srcAspect -gt $dstAspect) {
        $cropH = $src.Height
        $cropW = $src.Height * $dstAspect
    } else {
        $cropW = $src.Width
        $cropH = $src.Width / $dstAspect
    }
    $cropX = ($src.Width - $cropW) / 2
    $cropY = ($src.Height - $cropH) / 2

    $cut = New-Object System.Drawing.Rectangle([int]$cropX, [int]$cropY, [int]$cropW, [int]$cropH)
    $cropped = $src.Clone($cut, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)

    $canvas = New-Object System.Drawing.Bitmap($FaceW, $FaceH, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($canvas)
    Set-HighQuality $g
    $g.Clear([System.Drawing.Color]::Transparent)
    $dst = New-Object System.Drawing.RectangleF(0, 0, $FaceW, $FaceH)
    $g.DrawImage($cropped, $dst)
    $g.Dispose()
    $cropped.Dispose()
    $canvas.Save($dstPath, [System.Drawing.Imaging.ImageFormat]::Png)
    $canvas.Dispose()
    $src.Dispose()
    "  $(Split-Path $dstPath -Leaf): static face ${FaceW}x${FaceH}"
}

function Convert-AnimatedFace([string]$srcPath, [string]$dstPath, [int]$framesPerRow) {
    $img = [System.Drawing.Image]::FromFile($srcPath)
    try {
        $dim = New-Object System.Drawing.Imaging.FrameDimension($img.FrameDimensionsList[0])
        $srcFrames = $img.GetFrameCount($dim)
        $delays = $img.GetPropertyItem(0x5100).Value
        $totalMs = 0
        for ($i = 0; $i -lt $srcFrames; $i++) { $totalMs += [BitConverter]::ToUInt32($delays, $i * 4) * 10 }
        # Resample the GIF timeline onto the editor tick (one sprite frame per tick).
        $outFrames = [int][math]::Max(1, [math]::Round($totalMs / $TickMs))

        $rows = [int][math]::Ceiling($outFrames / $framesPerRow)
        $sheet = New-Object System.Drawing.Bitmap(($FaceW * $framesPerRow), ($FaceH * $rows), [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
        $sg = [System.Drawing.Graphics]::FromImage($sheet)
        Set-HighQuality $sg
        $sg.Clear([System.Drawing.Color]::Transparent)

        # Letterbox the GIF viewport into the frame cell (whole animation stays visible).
        $scale = [math]::Min($FaceW / $img.Width, $FaceH / $img.Height)
        $dw = $img.Width * $scale
        $dh = $img.Height * $scale
        $dx = ($FaceW - $dw) / 2
        $dy = ($FaceH - $dh) / 2

        for ($k = 0; $k -lt $outFrames; $k++) {
            $srcIndex = [int][math]::Round($k * ($srcFrames - 1) / [math]::Max(1, $outFrames - 1))
            [void]$img.SelectActiveFrame($dim, $srcIndex)
            $col = $k % $framesPerRow
            $row = [int][math]::Floor($k / $framesPerRow)
            $dst = New-Object System.Drawing.RectangleF(($col * $FaceW + $dx), ($row * $FaceH + $dy), $dw, $dh)
            $sg.DrawImage($img, $dst)
        }
        $sg.Dispose()
        $sheet.Save($dstPath, [System.Drawing.Imaging.ImageFormat]::Png)
        $sheet.Dispose()
        "  $(Split-Path $dstPath -Leaf): $outFrames frames from $srcFrames (${totalMs} ms) in ${framesPerRow}x$rows grid"
    } finally {
        $img.Dispose()
    }
}

# Fixed order = pads use asset (pad % 6). Keep in sync with kPadFaces in source/editor.cpp.
Convert-StaticFace  (Join-Path $ResourcesDir 'blac cat.png')  (Join-Path $ResourcesDir 'face_blac_cat.png')
Convert-StaticFace  (Join-Path $ResourcesDir 'cathi.png')     (Join-Path $ResourcesDir 'face_cathi.png')
Convert-AnimatedFace (Join-Path $ResourcesDir 'cat-kitty.gif') (Join-Path $ResourcesDir 'face_cat_kitty.png') 9
Convert-StaticFace  (Join-Path $ResourcesDir 'catlook.png')   (Join-Path $ResourcesDir 'face_catlook.png')
Convert-StaticFace  (Join-Path $ResourcesDir 'catstare.png')  (Join-Path $ResourcesDir 'face_catstare.png')
Convert-AnimatedFace (Join-Path $ResourcesDir 'kitten.gif')    (Join-Path $ResourcesDir 'face_kitten.png') 5
"done"

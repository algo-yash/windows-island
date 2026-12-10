# make-icon.ps1 — regenerates resources\app.ico (a dark pill on a transparent
# background) at 16, 24, 32, 48, 64 and 256 px, PNG-encoded ICO entries.
# Usage: powershell -ExecutionPolicy Bypass -File scripts\make-icon.ps1
param([string]$Out = (Join-Path $PSScriptRoot "..\resources\app.ico"))

Add-Type -AssemblyName System.Drawing
$sizes = 16, 24, 32, 48, 64, 256
$images = foreach ($s in $sizes) {
    $bmp = New-Object System.Drawing.Bitmap $s, $s, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.SmoothingMode = 'AntiAlias'
    $g.Clear([System.Drawing.Color]::Transparent)
    $h = [Math]::Max(6, [int]($s * 0.42)); $w = $s - [Math]::Max(1, [int]($s * 0.06)) * 2
    $x = ($s - $w) / 2; $y = ($s - $h) / 2; $r = $h
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $path.AddArc($x, $y, $r, $h, 90, 180); $path.AddArc($x + $w - $r, $y, $r, $h, 270, 180); $path.CloseFigure()
    $g.FillPath((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 12, 12, 14))), $path)
    $pen = New-Object System.Drawing.Pen ([System.Drawing.Color]::FromArgb(255, 70, 70, 78)), ([Math]::Max(1, $s / 48))
    $g.DrawPath($pen, $path)
    $dot = [Math]::Max(2, [int]($h * 0.38))
    $g.FillEllipse((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(255, 52, 199, 89))),
        [float]($x + $w - $r / 2 - $dot / 2 - $h * 0.1), [float]($y + ($h - $dot) / 2), $dot, $dot)
    $g.Dispose()
    $ms = New-Object System.IO.MemoryStream
    $bmp.Save($ms, [System.Drawing.Imaging.ImageFormat]::Png); $bmp.Dispose()
    , $ms.ToArray()
}
$fs = [System.IO.File]::Create($Out); $bw = New-Object System.IO.BinaryWriter $fs
$bw.Write([UInt16]0); $bw.Write([UInt16]1); $bw.Write([UInt16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $s = $sizes[$i]; $d = if ($s -ge 256) { 0 } else { $s }
    $bw.Write([byte]$d); $bw.Write([byte]$d); $bw.Write([byte]0); $bw.Write([byte]0)
    $bw.Write([UInt16]1); $bw.Write([UInt16]32); $bw.Write([UInt32]$images[$i].Length); $bw.Write([UInt32]$offset)
    $offset += $images[$i].Length
}
foreach ($img in $images) { $bw.Write($img) }
$bw.Close()
Write-Host "Wrote $Out"

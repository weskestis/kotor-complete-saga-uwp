# UWP requires five PNG sizes. Draw the development badge at each size
# so no retail game art, fonts or external image packages are required.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$assets = Join-Path $PSScriptRoot 'Assets'
New-Item -ItemType Directory -Path $assets -Force | Out-Null

function New-NativeTile([string]$Name, [int]$Width, [int]$Height) {
    $image = [Drawing.Bitmap]::new($Width, $Height)
    $g = [Drawing.Graphics]::FromImage($image)
    $g.SmoothingMode = [Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $g.TextRenderingHint = [Drawing.Text.TextRenderingHint]::AntiAliasGridFit
    $g.Clear([Drawing.Color]::FromArgb(9, 26, 39))
    $cold = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(108, 219, 234))
    $gold = [Drawing.SolidBrush]::new([Drawing.Color]::FromArgb(250, 188, 92))
    $font = [Drawing.Font]::new('Segoe UI', $Height * 0.49, [Drawing.FontStyle]::Bold, [Drawing.GraphicsUnit]::Pixel)
    $format = [Drawing.StringFormat]::new()
    $format.Alignment = [Drawing.StringAlignment]::Center
    $format.LineAlignment = [Drawing.StringAlignment]::Center
    try {
        $g.DrawString('K1', $font, $cold, [Drawing.PointF]::new($Width * 0.5, $Height * 0.46), $format)
        $g.FillRectangle($gold, [Drawing.RectangleF]::new(($Width - $Height * 0.57) / 2, $Height * 0.78, $Height * 0.57, $Height * 0.04))
        $image.Save((Join-Path $assets ($Name + '.png')), [Drawing.Imaging.ImageFormat]::Png)
    } finally {
        foreach ($item in $format, $font, $gold, $cold, $g, $image) { $item.Dispose() }
    }
}
New-NativeTile Square150x150Logo 150 150
New-NativeTile Square44x44Logo 44 44
New-NativeTile Wide310x150Logo 310 150
New-NativeTile StoreLogo 50 50
New-NativeTile SplashScreen 620 300

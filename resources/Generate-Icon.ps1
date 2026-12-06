[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string] $OutputPath
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$bitmap = [System.Drawing.Bitmap]::new(256, 256)
$graphics = [System.Drawing.Graphics]::FromImage($bitmap)
try {
    $graphics.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::AntiAlias
    $graphics.Clear([System.Drawing.Color]::Transparent)
    $bodyRect = [System.Drawing.Rectangle]::new(34, 58, 164, 140)
    $terminalRect = [System.Drawing.Rectangle]::new(198, 102, 25, 52)
    $fillRect = [System.Drawing.Rectangle]::new(50, 74, 130, 108)
    $bodyPen = [System.Drawing.Pen]::new([System.Drawing.Color]::FromArgb(255, 255, 255), 14)
    $green = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(16, 124, 72))
    $dark = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(25, 35, 45))
    try {
        $graphics.FillRectangle($dark, 0, 0, 256, 256)
        $graphics.FillEllipse($dark, 0, 0, 256, 256)
        $graphics.DrawRectangle($bodyPen, $bodyRect)
        $graphics.FillRectangle($bodyPen.Brush, $terminalRect)
        $graphics.FillRectangle($green, $fillRect)
        $bolt = [System.Drawing.Point[]] @(
            [System.Drawing.Point]::new(126, 69),
            [System.Drawing.Point]::new(83, 139),
            [System.Drawing.Point]::new(119, 139),
            [System.Drawing.Point]::new(105, 188),
            [System.Drawing.Point]::new(161, 119),
            [System.Drawing.Point]::new(124, 119)
        )
        $graphics.FillPolygon([System.Drawing.Brushes]::White, $bolt)
    } finally {
        $green.Dispose()
        $dark.Dispose()
        $bodyPen.Dispose()
    }

    $icon = [System.Drawing.Icon]::FromHandle($bitmap.GetHicon())
    $directory = Split-Path -Parent $OutputPath
    [IO.Directory]::CreateDirectory($directory) | Out-Null
    $stream = [IO.File]::Open($OutputPath, [IO.FileMode]::Create)
    try {
        $icon.Save($stream)
    } finally {
        $stream.Dispose()
        $icon.Dispose()
    }
} finally {
    $graphics.Dispose()
    $bitmap.Dispose()
}

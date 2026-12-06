[CmdletBinding()]
param(
    [Parameter(Mandatory)]
    [string] $OutputPath
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

$sizes = @(16, 20, 24, 32, 48, 64, 128, 256)

function New-IconBitmap([int] $size) {
    $bitmap = [System.Drawing.Bitmap]::new($size, $size)
    $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
    try {
        $graphics.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
        $graphics.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
        $graphics.Clear([System.Drawing.Color]::Transparent)
        $scale = $size / 256.0
        $rect = [System.Drawing.RectangleF]::new(12 * $scale, 12 * $scale, 232 * $scale, 232 * $scale)
        $path = [System.Drawing.Drawing2D.GraphicsPath]::new()
        $radius = 48 * $scale
        try {
            $path.AddArc($rect.X, $rect.Y, $radius, $radius, 180, 90)
            $path.AddArc($rect.Right - $radius, $rect.Y, $radius, $radius, 270, 90)
            $path.AddArc($rect.Right - $radius, $rect.Bottom - $radius, $radius, $radius, 0, 90)
            $path.AddArc($rect.X, $rect.Bottom - $radius, $radius, $radius, 90, 90)
            $path.CloseFigure()
            $blue = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(37, 99, 235))
            try {
                $graphics.FillPath($blue, $path)
            } finally {
                $blue.Dispose()
            }
        } finally {
            $path.Dispose()
        }

        $outlineWidth = [Math]::Max(2, [int](14 * $scale))
        $outline = [System.Drawing.Pen]::new([System.Drawing.Color]::White, $outlineWidth)
        $green = [System.Drawing.SolidBrush]::new([System.Drawing.Color]::FromArgb(34, 197, 94))
        try {
            $body = [System.Drawing.Rectangle]::new(
                [int](50 * $scale), [int](70 * $scale),
                [int](144 * $scale), [int](116 * $scale))
            $terminal = [System.Drawing.Rectangle]::new(
                [int](194 * $scale), [int](104 * $scale),
                [int](18 * $scale), [int](48 * $scale))
            $graphics.DrawRectangle($outline, $body)
            $graphics.FillRectangle($outline.Brush, $terminal)
            $inset = [Math]::Max(2, [int](14 * $scale))
            $fill = [System.Drawing.Rectangle]::new(
                $body.X + $inset,
                $body.Y + $inset,
                [Math]::Max(1, $body.Width - (2 * $inset)),
                [Math]::Max(1, $body.Height - (2 * $inset)))
            $graphics.FillRectangle($green, $fill)

            $bolt = [System.Drawing.Point[]] @(
                [System.Drawing.Point]::new([int](126 * $scale), [int](74 * $scale)),
                [System.Drawing.Point]::new([int](88 * $scale), [int](136 * $scale)),
                [System.Drawing.Point]::new([int](119 * $scale), [int](136 * $scale)),
                [System.Drawing.Point]::new([int](108 * $scale), [int](184 * $scale)),
                [System.Drawing.Point]::new([int](158 * $scale), [int](120 * $scale)),
                [System.Drawing.Point]::new([int](126 * $scale), [int](120 * $scale))
            )
            $graphics.FillPolygon([System.Drawing.Brushes]::White, $bolt)
        } finally {
            $green.Dispose()
            $outline.Dispose()
        }
        return $bitmap
    } finally {
        $graphics.Dispose()
    }
}

$directory = Split-Path -Parent $OutputPath
[IO.Directory]::CreateDirectory($directory) | Out-Null
$pngs = [Collections.Generic.List[byte[]]]::new()
$bitmaps = [Collections.Generic.List[System.Drawing.Bitmap]]::new()
try {
    foreach ($size in $sizes) {
        $bitmap = New-IconBitmap $size
        $bitmaps.Add($bitmap)
        $memory = [IO.MemoryStream]::new()
        try {
            $bitmap.Save($memory, [System.Drawing.Imaging.ImageFormat]::Png)
            $pngs.Add($memory.ToArray())
        } finally {
            $memory.Dispose()
        }
    }

    $stream = [IO.File]::Open($OutputPath, [IO.FileMode]::Create)
    try {
        $writer = [IO.BinaryWriter]::new($stream)
        try {
            $writer.Write([uint16] 0)
            $writer.Write([uint16] 1)
            $writer.Write([uint16] $sizes.Count)
            $offset = 6 + (16 * $sizes.Count)
            for ($index = 0; $index -lt $sizes.Count; $index++) {
                $size = $sizes[$index]
                $data = $pngs[$index]
                $writer.Write([byte] $(if ($size -eq 256) { 0 } else { $size }))
                $writer.Write([byte] $(if ($size -eq 256) { 0 } else { $size }))
                $writer.Write([byte] 0)
                $writer.Write([byte] 0)
                $writer.Write([uint16] 1)
                $writer.Write([uint16] 32)
                $writer.Write([uint32] $data.Length)
                $writer.Write([uint32] $offset)
                $offset += $data.Length
            }
            foreach ($data in $pngs) {
                $writer.Write($data)
            }
        } finally {
            $writer.Dispose()
        }
    } finally {
        $stream.Dispose()
    }
} finally {
    foreach ($bitmap in $bitmaps) {
        $bitmap.Dispose()
    }
}

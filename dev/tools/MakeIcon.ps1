# Regenerates src/cli/resources/astra.ico from the logo in site/assets/astra.svg.
# The SVG is three flat shapes, so they are redrawn here with System.Drawing rather
# than pulling in an SVG rasterizer. Keep the coordinates in sync with the SVG.
param([string]$Output = "$PSScriptRoot/../../src/cli/resources/astra.ico")
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing

function New-AstraFrame([int]$Size)
{
    $Bitmap = New-Object System.Drawing.Bitmap $Size, $Size, ([System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $G = [System.Drawing.Graphics]::FromImage($Bitmap)
    $G.SmoothingMode = 'AntiAlias'
    $G.PixelOffsetMode = 'HighQuality'
    $G.Clear([System.Drawing.Color]::Transparent)
    $G.ScaleTransform($Size / 64.0, $Size / 64.0)

    # <rect width="64" height="64" rx="15" fill="#7c4ddb"/>
    $R = 15.0; $D = $R * 2
    $Card = New-Object System.Drawing.Drawing2D.GraphicsPath
    $Card.AddArc(0, 0, $D, $D, 180, 90)
    $Card.AddArc(64 - $D, 0, $D, $D, 270, 90)
    $Card.AddArc(64 - $D, 64 - $D, $D, $D, 0, 90)
    $Card.AddArc(0, 64 - $D, $D, $D, 90, 90)
    $Card.CloseFigure()
    $G.FillPath((New-Object System.Drawing.SolidBrush ([System.Drawing.Color]::FromArgb(0x7c, 0x4d, 0xdb))), $Card)

    $White = [System.Drawing.Brushes]::White
    # M27 12h10l15 40H42L32 25.33 22 52H12Z
    $G.FillPolygon($White, [System.Drawing.PointF[]]@(
        [System.Drawing.PointF]::new(27, 12), [System.Drawing.PointF]::new(37, 12), [System.Drawing.PointF]::new(52, 52),
        [System.Drawing.PointF]::new(42, 52), [System.Drawing.PointF]::new(32, 25.33), [System.Drawing.PointF]::new(22, 52),
        [System.Drawing.PointF]::new(12, 52)))
    # m32 39 4.75 5L32 49l-4.75-5Z
    $G.FillPolygon($White, [System.Drawing.PointF[]]@(
        [System.Drawing.PointF]::new(32, 39), [System.Drawing.PointF]::new(36.75, 44),
        [System.Drawing.PointF]::new(32, 49), [System.Drawing.PointF]::new(27.25, 44)))
    $G.Dispose()
    return $Bitmap
}

# 256 px frames are stored as PNG; smaller ones as 32-bit DIBs, which every icon
# reader (rc.exe, LoadImage, .NET, older shells) understands.
function ConvertTo-IconFrame([System.Drawing.Bitmap]$Bitmap)
{
    $Stream = New-Object System.IO.MemoryStream
    if ($Bitmap.Width -ge 256)
    {
        $Bitmap.Save($Stream, [System.Drawing.Imaging.ImageFormat]::Png)
        return , $Stream.ToArray()
    }
    $Size = $Bitmap.Width
    $MaskStride = [int]([Math]::Ceiling($Size / 32.0) * 4)
    $W = New-Object System.IO.BinaryWriter $Stream
    # BITMAPINFOHEADER; the height covers the colour rows plus the AND mask.
    $W.Write([UInt32]40); $W.Write([Int32]$Size); $W.Write([Int32]($Size * 2))
    $W.Write([UInt16]1); $W.Write([UInt16]32); $W.Write([UInt32]0)
    $W.Write([UInt32]($Size * $Size * 4 + $MaskStride * $Size))
    $W.Write([Int32]0); $W.Write([Int32]0); $W.Write([UInt32]0); $W.Write([UInt32]0)
    for ($Y = $Size - 1; $Y -ge 0; --$Y)
    {
        for ($X = 0; $X -lt $Size; ++$X)
        {
            $C = $Bitmap.GetPixel($X, $Y)
            $W.Write([byte]$C.B); $W.Write([byte]$C.G); $W.Write([byte]$C.R); $W.Write([byte]$C.A)
        }
    }
    # Alpha carries transparency, so the AND mask stays all zero.
    $W.Write((New-Object byte[] ($MaskStride * $Size)))
    $W.Flush()
    return , $Stream.ToArray()
}

# ICO container: header, one directory entry per size, then the frame data.
$Sizes = 16, 20, 24, 32, 40, 48, 64, 256
$Frames = foreach ($Size in $Sizes) { $Bitmap = New-AstraFrame $Size; , (ConvertTo-IconFrame $Bitmap); $Bitmap.Dispose() }
$Out = New-Object System.IO.MemoryStream
$W = New-Object System.IO.BinaryWriter $Out
$W.Write([UInt16]0); $W.Write([UInt16]1); $W.Write([UInt16]$Sizes.Count)
$Offset = 6 + 16 * $Sizes.Count
for ($I = 0; $I -lt $Sizes.Count; ++$I)
{
    $Dimension = if ($Sizes[$I] -ge 256) { 0 } else { $Sizes[$I] }
    $W.Write([byte]$Dimension); $W.Write([byte]$Dimension); $W.Write([byte]0); $W.Write([byte]0)
    $W.Write([UInt16]1); $W.Write([UInt16]32)
    $W.Write([UInt32]$Frames[$I].Length); $W.Write([UInt32]$Offset)
    $Offset += $Frames[$I].Length
}
foreach ($Frame in $Frames) { $W.Write($Frame) }
$W.Flush()
$Output = [System.IO.Path]::GetFullPath($Output)
[System.IO.Directory]::CreateDirectory([System.IO.Path]::GetDirectoryName($Output)) | Out-Null
[System.IO.File]::WriteAllBytes($Output, $Out.ToArray())
Write-Host "Wrote $Output ($($Out.Length) bytes, sizes $($Sizes -join ', '))"

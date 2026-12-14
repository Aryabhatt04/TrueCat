param(
    [string]$InputImg = "C:\Users\Dhruv\.gemini\antigravity\brain\0b5663be-1362-411f-872d-6997372b67eb\.user_uploaded\media_1797250835898_bdce1e8b.jpg",
    [string]$OutputIco = "assets\TrueCat.ico"
)

Add-Type -AssemblyName System.Drawing

$dir = Split-Path -Parent $OutputIco
if ($dir -and -not (Test-Path $dir)) {
    New-Item -ItemType Directory -Path $dir | Out-Null
}

$src = [System.Drawing.Bitmap]::FromFile($InputImg)
$sizes = @(16, 32, 48, 64, 128)

$ms = New-Object System.IO.MemoryStream
$bw = New-Object System.IO.BinaryWriter($ms)

# ICONDIR header: Reserved (0), Type (1 = ICO), Count
$bw.Write([uint16]0)
$bw.Write([uint16]1)
$bw.Write([uint16]$sizes.Count)

$entriesOffset = 6 + (16 * $sizes.Count)
$imageBlobs = @()

foreach ($sz in $sizes) {
    $bmp = New-Object System.Drawing.Bitmap($sz, $sz, [System.Drawing.Imaging.PixelFormat]::Format32bppArgb)
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    # Clip to a rounded rectangle matching the silver app-icon bezel
    $radius = [Math]::Max(2.0, $sz * 0.22)
    $path = New-Object System.Drawing.Drawing2D.GraphicsPath
    $d = $radius * 2.0
    $path.AddArc(0, 0, $d, $d, 180, 90)
    $path.AddArc($sz - $d, 0, $d, $d, 270, 90)
    $path.AddArc($sz - $d, $sz - $d, $d, $d, 0, 90)
    $path.AddArc(0, $sz - $d, $d, $d, 90, 90)
    $path.CloseFigure()
    $g.SetClip($path)
    $g.DrawImage($src, 0, 0, $sz, $sz)
    $path.Dispose()
    $g.Dispose()

    # Build 32-bit BGRA DIB (compatible with all windres & Windows versions)
    $imgStream = New-Object System.IO.MemoryStream
    $ibw = New-Object System.IO.BinaryWriter($imgStream)

    $andStride = [int](((($sz + 31) -band -32)) / 8)
    $xorSize = $sz * $sz * 4
    $andSize = $andStride * $sz

    # BITMAPINFOHEADER (40 bytes), height = sz * 2 (XOR + AND masks)
    $ibw.Write([uint32]40)
    $ibw.Write([int32]$sz)
    $ibw.Write([int32]($sz * 2))
    $ibw.Write([uint16]1)
    $ibw.Write([uint16]32)
    $ibw.Write([uint32]0)
    $ibw.Write([uint32]($xorSize + $andSize))
    $ibw.Write([int32]0)
    $ibw.Write([int32]0)
    $ibw.Write([uint32]0)
    $ibw.Write([uint32]0)

    # Bottom-up BGRA pixels
    for ($y = $sz - 1; $y -ge 0; $y--) {
        for ($x = 0; $x -lt $sz; $x++) {
            $c = $bmp.GetPixel($x, $y)
            $ibw.Write([byte]$c.B)
            $ibw.Write([byte]$c.G)
            $ibw.Write([byte]$c.R)
            $ibw.Write([byte]$c.A)
        }
    }

    # AND mask (all 0s since 32-bit alpha channel handles transparency)
    $zeros = New-Object byte[] $andSize
    $ibw.Write($zeros)

    $ibw.Flush()
    $imageBlobs += ,($imgStream.ToArray())
    $ibw.Dispose()
    $bmp.Dispose()
}

$src.Dispose()

$currentOffset = $entriesOffset
for ($i = 0; $i -lt $sizes.Count; $i++) {
    $sz = $sizes[$i]
    $blob = $imageBlobs[$i]
    $wByte = if ($sz -ge 256) { [byte]0 } else { [byte]$sz }
    $bw.Write($wByte)
    $bw.Write($wByte)
    $bw.Write([byte]0)
    $bw.Write([byte]0)
    $bw.Write([uint16]1)
    $bw.Write([uint16]32)
    $bw.Write([uint32]$blob.Length)
    $bw.Write([uint32]$currentOffset)
    $currentOffset += $blob.Length
}

foreach ($blob in $imageBlobs) {
    $bw.Write($blob)
}

$bw.Flush()
[System.IO.File]::WriteAllBytes($OutputIco, $ms.ToArray())
$bw.Dispose()
Write-Host "Generated $OutputIco ($($sizes -join ', ') px)"

param(
    [string]$InputPng = "C:\Users\Dhruv\.gemini\antigravity\brain\0b5663be-1362-411f-872d-6997372b67eb\white_cat_run_spritesheet_v3_1797077984788.png",
    [string]$OutputHeader = "src\core\cat_sprite.h",
    [int]$Frames = 8,
    [int]$OutW = 128
)

Add-Type -AssemblyName System.Drawing

$src = [System.Drawing.Bitmap]::FromFile($InputPng)
$frameW = [int]($src.Width / $Frames)
$frameH = $src.Height

# Strip solid white exterior background via flood-fill if top-left pixel is opaque white
$tl = $src.GetPixel(0, 0)
if ($tl.A -gt 240 -and $tl.R -gt 235 -and $tl.G -gt 235 -and $tl.B -gt 235) {
    $w = $src.Width
    $h = $src.Height
    $visited = New-Object bool[] ($w * $h)
    $q = New-Object System.Collections.Generic.Queue[int]
    $q.Enqueue(0)
    $visited[0] = $true
    while ($q.Count -gt 0) {
        $idx = $q.Dequeue()
        $x = $idx % $w
        $y = [int]($idx / $w)
        $src.SetPixel($x, $y, [System.Drawing.Color]::Transparent)
        foreach ($n in @(($x + 1, $y), ($x - 1, $y), ($x, $y + 1), ($x, $y - 1))) {
            $nx = $n[0]; $ny = $n[1]
            if ($nx -ge 0 -and $nx -lt $w -and $ny -ge 0 -and $ny -lt $h) {
                $nidx = $ny * $w + $nx
                if (-not $visited[$nidx]) {
                    $c = $src.GetPixel($nx, $ny)
                    if ($c.A -gt 200 -and $c.R -gt 225 -and $c.G -gt 225 -and $c.B -gt 225) {
                        $visited[$nidx] = $true
                        $q.Enqueue($nidx)
                    }
                }
            }
        }
    }
}

# Find tight vertical bounds (minY..maxY) of non-transparent pixels across the whole strip
$minY = $frameH - 1
$maxY = 0
for ($y = 0; $y -lt $frameH; $y++) {
    for ($x = 0; $x -lt $src.Width; $x++) {
        if ($src.GetPixel($x, $y).A -gt 20) {
            if ($y -lt $minY) { $minY = $y }
            if ($y -gt $maxY) { $maxY = $y }
            break
        }
    }
}

if ($maxY -le $minY) {
    $minY = 0
    $maxY = $frameH - 1
}

$cropH = ($maxY - $minY) + 1
$OutH = [Math]::Max(18, [int][Math]::Round($OutW * $cropH / $frameW))

$sb = [System.Text.StringBuilder]::new()
[void]$sb.AppendLine("#pragma once")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("#include <array>")
[void]$sb.AppendLine("#include <cstdint>")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("namespace cpu_cat {")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("constexpr int kSpriteWidth = $OutW;")
[void]$sb.AppendLine("constexpr int kSpriteHeight = $OutH;")
[void]$sb.AppendLine("constexpr int kFrameCount = $Frames;")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("using SpriteFrame = std::array<uint32_t, kSpriteWidth * kSpriteHeight>;")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("constexpr std::array<SpriteFrame, kFrameCount> kCatFrames = {{")

for ($f = 0; $f -lt $Frames; $f++) {
    $dst = New-Object System.Drawing.Bitmap($OutW, $OutH, [System.Drawing.Imaging.PixelFormat]::Format32bppPArgb)
    $g = [System.Drawing.Graphics]::FromImage($dst)
    $g.InterpolationMode = [System.Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
    $g.SmoothingMode = [System.Drawing.Drawing2D.SmoothingMode]::HighQuality
    $g.PixelOffsetMode = [System.Drawing.Drawing2D.PixelOffsetMode]::HighQuality
    $g.Clear([System.Drawing.Color]::Transparent)

    $srcRect = New-Object System.Drawing.Rectangle(($f * $frameW), $minY, $frameW, $cropH)
    $dstRect = New-Object System.Drawing.Rectangle(0, 0, $OutW, $OutH)
    $g.DrawImage($src, $dstRect, $srcRect, [System.Drawing.GraphicsUnit]::Pixel)
    $g.Dispose()

    [void]$sb.AppendLine("    // Frame $f")
    [void]$sb.AppendLine("    {")
    for ($y = 0; $y -lt $OutH; $y++) {
        $line = "        "
        for ($x = 0; $x -lt $OutW; $x++) {
            $c = $dst.GetPixel($x, $y)
            $val = ([uint32]$c.A -shl 24) -bor ([uint32]$c.R -shl 16) -bor ([uint32]$c.G -shl 8) -bor ([uint32]$c.B)
            $line += ("0x{0:X8}," -f $val)
        }
        [void]$sb.AppendLine($line)
    }
    [void]$sb.AppendLine("    },")
    $dst.Dispose()
}

$src.Dispose()
[void]$sb.AppendLine("}};")
[void]$sb.AppendLine("")
[void]$sb.AppendLine("} // namespace cpu_cat")

[System.IO.File]::WriteAllText($OutputHeader, $sb.ToString())
Write-Host "Generated $OutputHeader ($Frames frames at ${OutW}x${OutH}, cropped Y: $minY..$maxY)"

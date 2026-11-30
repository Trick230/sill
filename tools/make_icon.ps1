# Draws resources/sill.ico and docs/assets/logo.png: a seal, in one colour. Run only to change them.
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
$out = Join-Path (Split-Path $PSScriptRoot) 'resources\sill.ico'

function Point([double]$x, [double]$y) { [Drawing.PointF]::new($x, $y) }

function New-Image([int]$size) {
  $big = 1024
  $ink = [Drawing.Color]::FromArgb(24, 24, 26)
  $inkBrush = New-Object Drawing.SolidBrush $ink
  $paperBrush = New-Object Drawing.SolidBrush ([Drawing.Color]::FromArgb(250, 250, 250))
  $bitmap = New-Object Drawing.Bitmap $big, $big
  $g = [Drawing.Graphics]::FromImage($bitmap)
  $g.SmoothingMode = 'AntiAlias'
  $tile = New-Object Drawing.Drawing2D.GraphicsPath
  $r = 440
  $tile.AddArc(32, 32, $r, $r, 180, 90); $tile.AddArc(992 - $r, 32, $r, $r, 270, 90)
  $tile.AddArc(992 - $r, 992 - $r, $r, $r, 0, 90); $tile.AddArc(32, 992 - $r, $r, $r, 90, 90)
  $tile.CloseFigure()
  $g.FillPath($inkBrush, $tile)
  # Tail, back, head, muzzle, chest, belly, tail.
  $seal = New-Object Drawing.Drawing2D.GraphicsPath
  $seal.AddBeziers([Drawing.PointF[]]@((Point 150 560),
      (Point 215 560), (Point 265 600), (Point 300 640),
      (Point 400 620), (Point 540 560), (Point 575 400),
      (Point 595 285), (Point 680 220), (Point 765 240),
      (Point 815 252), (Point 850 290), (Point 880 340),
      (Point 892 372), (Point 872 402), (Point 830 404),
      (Point 800 406), (Point 790 430), (Point 792 480),
      (Point 800 590), (Point 805 735), (Point 730 778),
      (Point 690 800), (Point 430 806), (Point 300 770),
      (Point 250 790), (Point 200 800), (Point 140 790),
      (Point 165 750), (Point 190 720), (Point 225 700),
      (Point 185 670), (Point 150 620), (Point 150 560)))
  $seal.CloseFigure()
  $g.FillPath($paperBrush, $seal)
  $eye = if ($size -lt 32) { 64 } else { 44 }
  $g.FillEllipse($inkBrush, 760 - $eye / 2, 322 - $eye / 2, $eye, $eye)
  if ($size -ge 32) {
    $pen = New-Object Drawing.Pen $ink, 30
    $pen.StartCap = 'Round'; $pen.EndCap = 'Round'
    $g.DrawBezier($pen, (Point 640 600), (Point 650 680), (Point 610 735), (Point 525 762))
  }
  $g.Dispose()
  $small = New-Object Drawing.Bitmap $size, $size
  $g = [Drawing.Graphics]::FromImage($small)
  $g.InterpolationMode = 'HighQualityBicubic'; $g.PixelOffsetMode = 'HighQuality'
  $g.DrawImage($bitmap, 0, 0, $size, $size)
  $g.Dispose(); $bitmap.Dispose()
  $stream = New-Object IO.MemoryStream
  $small.Save($stream, [Drawing.Imaging.ImageFormat]::Png); $small.Dispose()
  return , $stream.ToArray()
}

$sizes = 16, 20, 24, 32, 48, 64, 256
$images = foreach ($s in $sizes) { , (New-Image $s) }
$file = New-Object IO.MemoryStream
$w = New-Object IO.BinaryWriter $file
$w.Write([uint16]0); $w.Write([uint16]1); $w.Write([uint16]$sizes.Count)
$offset = 6 + 16 * $sizes.Count
for ($i = 0; $i -lt $sizes.Count; $i++) {
  $side = [byte]($sizes[$i] % 256)
  $w.Write($side); $w.Write($side); $w.Write([byte]0); $w.Write([byte]0)
  $w.Write([uint16]1); $w.Write([uint16]32)
  $w.Write([uint32]$images[$i].Length); $w.Write([uint32]$offset)
  $offset += $images[$i].Length
}
foreach ($image in $images) { $w.Write([byte[]]$image) }
[IO.File]::WriteAllBytes($out, $file.ToArray())
$logo = Join-Path (Split-Path $PSScriptRoot) 'docs\assets\logo.png'
New-Item -ItemType Directory -Force (Split-Path $logo) | Out-Null
[IO.File]::WriteAllBytes($logo, $images[-1])
"$out $((Get-Item $out).Length) bytes"

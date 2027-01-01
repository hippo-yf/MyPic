# Rebuild the native icon from the landscape mark at each target resolution.
param([switch]$WelcomeOnly)
$ErrorActionPreference='Stop'
Add-Type -AssemblyName PresentationCore,WindowsBase
function New-Gradient($a,$b) {
    [Windows.Media.LinearGradientBrush]::new([Windows.Media.ColorConverter]::ConvertFromString($a),[Windows.Media.ColorConverter]::ConvertFromString($b),75.0)
}
function New-IconFrame([int]$size) {
    $visual=[Windows.Media.DrawingVisual]::new()
    $dc=$visual.RenderOpen()
    $dc.PushTransform([Windows.Media.ScaleTransform]::new($size/256.0,$size/256.0))
    $dc.PushTransform([Windows.Media.RotateTransform]::new(-12,130,123))
    $dc.DrawRoundedRectangle((New-Gradient '#B6A2FF' '#6347CB'),$null,[Windows.Rect]::new(41,27,200,177),30,30)
    $dc.Pop()
    $dc.DrawRoundedRectangle([Windows.Media.BrushConverter]::new().ConvertFromString('#41258D'),$null,[Windows.Rect]::new(12,55,220,178),33,33)
    $dc.PushClip([Windows.Media.RectangleGeometry]::new([Windows.Rect]::new(12,55,220,174),33,33))
    $dc.DrawRectangle((New-Gradient '#A399FF' '#FFE0E8'),$null,[Windows.Rect]::new(12,55,220,174))
    $radius=if($size -le 32){25}else{22}
    $dc.DrawEllipse((New-Gradient '#FFF9CA' '#FFCC79'),$null,[Windows.Point]::new(173,103),$radius,$radius)
    $dc.DrawGeometry((New-Gradient '#8366F9' '#5238C9'),$null,[Windows.Media.Geometry]::Parse('M 10 181 L 77 106 Q 86 96 95 106 L 216 230 H 10 Z'))
    $dc.DrawGeometry((New-Gradient '#5942C8' '#322678'),$null,[Windows.Media.Geometry]::Parse('M 86 102 L 119 207 L 195 211 L 95 106 Q 91 102 86 102 Z'))
    $dc.DrawGeometry((New-Gradient '#403493' '#241851'),$null,[Windows.Media.Geometry]::Parse('M 10 185 L 62 154 Q 69 150 78 154 L 118 176 Q 129 182 139 175 L 193 138 Q 202 132 210 139 L 234 158 V 231 H 10 Z'))
    $dc.Pop()
    $dc.Pop()
    $dc.Close()
    $bmp=[Windows.Media.Imaging.RenderTargetBitmap]::new($size,$size,96,96,[Windows.Media.PixelFormats]::Pbgra32)
    $bmp.Render($visual)
    # Keep small shell icons as DIBs with an AND mask. Pack larger entries
    # losslessly as PNG, including all original DPI variants.
    if ($size -lt 64) {
        $bgra=[Windows.Media.Imaging.FormatConvertedBitmap]::new($bmp,[Windows.Media.PixelFormats]::Bgra32,$null,0)
        $stride=4*$size
        $pixels=[byte[]]::new($stride*$size)
        $bgra.CopyPixels($pixels,$stride,0)
        $maskStride=4*[int][Math]::Ceiling($size/32.0)
        $mask=[byte[]]::new($maskStride*$size)
        $mem=[IO.MemoryStream]::new()
        $dib=[IO.BinaryWriter]::new($mem)
        $dib.Write([int]40)
        $dib.Write($size)
        $dib.Write([int](2*$size))
        $dib.Write([uint16]1)
        $dib.Write([uint16]32)
        $dib.Write([byte[]]::new(24))
        for ($row=0; $row -lt $size; $row++) {
            $offset=($size-1-$row)*$stride
            $dib.Write($pixels,$offset,$stride)
            for ($x=0; $x -lt $size; $x++) {
                if ($pixels[$offset+4*$x+3] -eq 0) {
                    $k=$row*$maskStride+($x -shr 3)
                    $mask[$k]=$mask[$k] -bor (128 -shr ($x%8))
                }
            }
        }
        $dib.Write($mask)
        $dib.Dispose()
        return ,$mem.ToArray()
    }
    $png=[Windows.Media.Imaging.PngBitmapEncoder]::new()
    $png.Frames.Add([Windows.Media.Imaging.BitmapFrame]::Create($bmp))
    $mem=[IO.MemoryStream]::new()
    $png.Save($mem)
    return ,$mem.ToArray()
}
[IO.File]::WriteAllBytes("$PSScriptRoot/welcome.png",(New-IconFrame 576))
if ($WelcomeOnly) { return }
$sizes=16,20,24,32,40,48,64,80,96,128,256
$frames=@{}
foreach($size in $sizes){$frames[$size]=New-IconFrame $size}
[IO.File]::WriteAllBytes("$PSScriptRoot/viewer.png",$frames[256])
$writer=[IO.BinaryWriter]::new([IO.File]::Create("$PSScriptRoot/viewer.ico"))
try {
    $writer.Write([uint16]0)
    $writer.Write([uint16]1)
    $writer.Write([uint16]$sizes.Count)
    $offset=6+16*$sizes.Count
    foreach($size in $sizes){
        $writer.Write([byte]($size%256))
        $writer.Write([byte]($size%256))
        $writer.Write([uint16]0)
        $writer.Write([uint16]1)
        $writer.Write([uint16]32)
        $writer.Write([int]$frames[$size].Length)
        $writer.Write([int]$offset)
        $offset+=$frames[$size].Length
    }
    foreach($size in $sizes){$writer.Write([byte[]]$frames[$size])}
} finally {$writer.Dispose()}

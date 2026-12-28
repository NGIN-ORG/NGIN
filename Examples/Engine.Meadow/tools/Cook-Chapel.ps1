# The material order matches Chapel.cpp. No network access is needed to play.
[CmdletBinding()]
param(
    [string]$Cache = "$PSScriptRoot/../../../build/chapel-cache",
    [string]$Output = "$PSScriptRoot/../content/chapel.bin"
)
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName PresentationCore
New-Item -ItemType Directory -Force -Path $Cache | Out-Null
$scans = [ordered]@{
    Bricks087 = 'B8492446D15FC3670BD8F5548A4BFAA40060BC3EA7F800379A4C7F75DFBA7251'
    Bricks008 = '5A12914A8E6FCE3D701B1B64374BCAEFBEA691006A9E049B8EE89A9786147D3D'
    Rock004   = '92B65E63D69EDDAB1BE06DE52B9F20E1D907F1B04033F1FA94264A499FD8BE7D'
    Wood080   = 'CEB4B882890CA5FF7F3EAA6F40B3B32D20957C0AA116CF8AB951C9010B339BF5'
}

$stream = [IO.MemoryStream]::new()
try {
    foreach ($scan in $scans.Keys) {
        $stem = "${scan}_1K-JPG"
        $zip = Join-Path $Cache "$stem.zip"
        if (!(Test-Path -LiteralPath $zip)) {
            Invoke-WebRequest "https://ambientcg.com/get?file=$stem.zip" -OutFile $zip
        }
        if ((Get-FileHash -LiteralPath $zip).Hash -ne $scans[$scan]) { throw "Check source revision for $scan" }
        $folder = Join-Path $Cache $stem
        Expand-Archive -LiteralPath $zip -DestinationPath $folder -Force
        foreach ($kind in 'Color','NormalDX') {
            $jpg = Join-Path $folder "${stem}_$kind.jpg"
            $image = [Windows.Media.Imaging.BitmapImage]::new()
            $image.BeginInit()
            $image.UriSource = [Uri](Resolve-Path -LiteralPath $jpg).Path
            $image.CacheOption = 'OnLoad'
            $image.DecodePixelWidth = 512
            $image.EndInit()
            if ($image.PixelHeight -ne 512) { throw "Expected a square scan at $jpg" }
            $rgb = [Windows.Media.Imaging.FormatConvertedBitmap]::new($image,[Windows.Media.PixelFormats]::Rgb24,$null,0)
            $pixels = [byte[]]::new(512 * 512 * 3)
            $rgb.CopyPixels($pixels, 512 * 3, 0)
            $stream.Write($pixels, 0, $pixels.Length)
        }
    }
    [IO.File]::WriteAllBytes([IO.Path]::GetFullPath($Output), $stream.ToArray())
} finally {
    $stream.Dispose()
}

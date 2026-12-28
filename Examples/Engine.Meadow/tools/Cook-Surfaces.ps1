# Run in a Windows developer shell. The player and editor use the committed
# BC mip chains directly and have no build or runtime download step.
[CmdletBinding()]
param(
    [string]$Cache = "$PSScriptRoot/../../../build/surface-cache",
    [string]$Output = "$PSScriptRoot/../content",
    [string]$Cooker
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Cache, $Output | Out-Null
if (!$Cooker) {
    $Cooker = Join-Path $Cache 'SurfaceCook.exe'
    & clang-cl /std:c++latest /O2 /EHsc "$PSScriptRoot/SurfaceCook.cpp" "/Fo$Cache/SurfaceCook.obj" "/Fe$Cooker" /link windowscodecs.lib ole32.lib
    if ($LASTEXITCODE) { throw 'SurfaceCook compilation failed' }
}

# The record order is shared with Surfaces.inl and BasinSurface.hlsli.
$scans = @(
    @('Grass001_4K-JPG', 'D16CE0597E072C0718EE0DA90B2A21BFA22D5C90C218B34BC7EDDAA2FD304C21'),
    @('Ground023_2K-JPG', 'AAEA0162927A2442098E823304BC268FA53B3A26DDB3630A142573E78948BD4C'),
    @('Ground036_2K-JPG', 'B3629751E93D2225C14D6E77B04EEF1CA9607BB3B5EA293314B5071F8D8EA541'),
    @('Ground058_2K-JPG', '0B7DEE952795E0863F38D9F0648BCE15C38B458524DA7B54DCBD4627429F87FD'),
    @('Moss001_2K-JPG', '647BE620484507AF3A0B09DA5BDEA068882A009FF51732C05231FECA6A8BD103'),
    @('Rock014_4K-JPG', '99004CEEEDCF0ED8AC4D06D0EDB4DBD914F2ED67EDC2C7478DC997F492B121F4'),
    @('Bark001_2K-JPG', 'BB7B274ED01FA4EC0A5DF3D6CE6AA2BD613831F88FE6A747C54F7F3F9A92CC85'),
    @('Bark010_2K-JPG', '360A6FABECDCE1D670FCF9FDACACF2E17598FAA8C4DC3795BFB578C60831A2F2'),
    @('LeafSet016_4K-JPG', '34C438B8D73F49EB5555508C27F19FEDCD9D3E1E25D930409B9129821A3E66D1')
)
$packs = @('sward.bin','outcrop.bin','wood.bin')

function Add-Map([IO.Stream]$stream, [string[]]$arguments) {
    $map = Join-Path $Cache 'map.bc'
    & $Cooker $map @arguments
    if ($LASTEXITCODE) { throw "SurfaceCook failed for $arguments" }
    $source = [IO.File]::OpenRead($map)
    try { $source.CopyTo($stream) } finally { $source.Dispose() }
}

for ($i = 0; $i -lt $packs.Count; ++$i) {
    $temporary = Join-Path $Cache ($packs[$i] + '.tmp')
    $stream = [IO.File]::Create($temporary)
    try {
        for ($j = 0; $j -lt 3; ++$j) {
            $name, $hash = $scans[3 * $i + $j]
            $zip = Join-Path $Cache "$name.zip"
            if (!(Test-Path -LiteralPath $zip)) {
                Invoke-WebRequest "https://ambientcg.com/get?file=$name.zip" -OutFile $zip
            }
            if ((Get-FileHash -LiteralPath $zip).Hash -ne $hash) { throw "Check source revision for $name" }
            $folder = Join-Path $Cache $name
            Expand-Archive -LiteralPath $zip -DestinationPath $folder -Force
            $prefix = Join-Path $folder "$($name)_"
            $side = if ($name -like '*_4K*') { 4096 } else { 2048 }
            $color = @($side, 'color', "$($prefix)Color.jpg")
            if ($name -like 'LeafSet*') { $color += "$($prefix)Opacity.jpg" }
            $ao = "$($prefix)AmbientOcclusion.jpg"
            if (!(Test-Path -LiteralPath $ao)) { $ao = '-' }
            Write-Host "Cooking $name"
            Add-Map $stream $color
            Add-Map $stream @(2048, 'normal', "$($prefix)NormalGL.jpg")
            Add-Map $stream @(1024, 'scalar', $ao, "$($prefix)Roughness.jpg", "$($prefix)Displacement.jpg")
        }
    } finally { $stream.Dispose() }
    Copy-Item -LiteralPath $temporary -Destination (Join-Path $Output $packs[$i])
}

$branch = Join-Path $Cache 'SprayCook.exe'
& clang-cl /std:c++latest /O2 /EHsc "$PSScriptRoot/SprayCook.cpp" "/Fo$Cache/SprayCook.obj" "/Fe$branch" /link windowscodecs.lib ole32.lib
if ($LASTEXITCODE) { throw 'SprayCook compilation failed' }
$oak = Join-Path $Cache 'LeafSet016_4K-JPG/LeafSet016_4K-JPG'
$spray = Join-Path $Cache 'spray.png'
& $branch $spray "$($oak)_Color.jpg" "$($oak)_Opacity.jpg"
if ($LASTEXITCODE) { throw 'Oak spray assembly failed' }
& $Cooker (Join-Path $Output 'spray.bin') 2048 color $spray
if ($LASTEXITCODE) { throw 'Oak spray compression failed' }

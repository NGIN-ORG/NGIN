#requires -Version 7.0
# Package a new, movable Windows review folder from the two staged products.
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Destination,
    [string] $Scene = (Join-Path $PSScriptRoot '../content/kit/mere.scene.json'),
    [ValidateSet('sector','reach')] [string] $Extent = 'reach',
    [ValidateRange(1,16)] [int] $Workers = 4
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../../..')).Path
$stage = Join-Path $root 'build/players/Engine.Meadow/stage'
$replay = Join-Path $root 'build/players/Meadow.Replay/stage/bin/Meadow.Replay.exe'
$files = @('bin/Engine.Meadow.exe', 'content.ngap', 'trees.bin', 'wood.bin', 'outcrop.bin',
           'sward.bin', 'spray.bin', 'aces2.rgba16f', 'agx.rgba16f', 'LICENSE', 'NOTICE.txt',
           'ProcThreeTree-LICENSE.txt', 'PostProcessing-NOTICE.md')
foreach ($name in $files) {
    if (!(Test-Path -LiteralPath (Join-Path $stage $name) -PathType Leaf)) { throw "Stage Engine.Meadow first. Missing $name" }
}
if (!(Test-Path -LiteralPath $replay -PathType Leaf)) { throw 'Stage Meadow.Replay first.' }
$Scene = (Resolve-Path -LiteralPath $Scene).Path
if (Test-Path -LiteralPath $Destination) { throw 'Choose a new folder. Export never replaces a package.' }
$target = (New-Item -ItemType Directory -Path $Destination).FullName
$null = New-Item -ItemType Directory -Path (Join-Path $target 'bin')
foreach ($name in $files) {
    Copy-Item -LiteralPath (Join-Path $stage $name) -Destination (Join-Path $target $name)
}
Copy-Item -LiteralPath $replay -Destination (Join-Path $target 'bin')
Copy-Item -LiteralPath $Scene -Destination (Join-Path $target 'world.scene.json')
Push-Location -LiteralPath $target
try {
    & ./bin/Engine.Meadow.exe --world $Extent --scene world.scene.json --cook-world world.ngworld --cook-workers $Workers
    if ($LASTEXITCODE) { throw 'Cook failed. This folder is incomplete.' }
    & ./bin/Meadow.Replay.exe --scene world.scene.json --baked-world world.ngworld
    if ($LASTEXITCODE) { throw 'The packaged route did not replay. Check the camera keys and world extent.' }
    $launch = @'
[CmdletBinding()]
param(
    [ValidateSet('d3d12', 'vulkan')] [string] $Api = 'd3d12',
    [switch] $Flight,
    [switch] $Replay
)

$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath $PSScriptRoot
try {
    $flags = @('--scene', 'world.scene.json', '--baked-world', 'world.ngworld')
    if ($Replay) {
        & ./bin/Meadow.Replay.exe @flags
    } else {
        if ($Flight) { $flags += @('--shot', 'flight') }
        & ./bin/Engine.Meadow.exe "--$Api" --world EXTENT --gi surface @flags
    }
    if ($LASTEXITCODE) { throw "World player exited with code $LASTEXITCODE" }
}
finally { Pop-Location }
'@
    $launch.Replace('EXTENT', $Extent) | Set-Content -LiteralPath Play.ps1 -Encoding utf8NoBOM
    Write-Output "Ready to review in $target"
}
finally { Pop-Location }

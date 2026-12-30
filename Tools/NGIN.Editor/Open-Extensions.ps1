#requires -Version 7.0
[CmdletBinding()]
param(
    [ValidateSet('Effects', 'Stack', 'Timeline', 'Materials', 'Survey', 'Spline')]
    [string] $Workspace = 'Effects',
    [ValidateSet('d3d12', 'vulkan')] [string] $Api = 'd3d12',
    [switch] $NoBuild,
    [switch] $Validation,
    [uint32] $Frames = 0,
    [string] $Capture
)

# Trust only these local sample builds. Never scan a project for executable code.
$ErrorActionPreference = 'Stop'
if (!$IsWindows) { throw 'The native extension samples require Windows.' }
if ($Capture -and $Frames) { throw 'Choose a capture or a windowed frame count.' }
if ($Capture) { $Capture = [IO.Path]::GetFullPath($Capture, (Get-Location).Path) }
$previousCC = $env:CC
$previousCXX = $env:CXX
Push-Location -LiteralPath (Join-Path $PSScriptRoot '../..')
try {
    $root = (Get-Location).Path
    $samples = Join-Path $root 'build/editor/extensions'
    $work = Join-Path $samples "work/$Workspace"
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    $cli = Join-Path $root 'build/dev/Tools/NGIN.CLI/ngin.exe'
    if (!$env:CC -and !$env:CXX) { $env:CC = 'clang-cl'; $env:CXX = 'clang-cl' }

    function Stage-EditorProduct([string] $Project, [string] $Output) {
        if ($NoBuild) { return }
        if (!(Test-Path -LiteralPath $cli -PathType Leaf)) { throw 'Build ngin_cli in build/dev first.' }
        & $cli stage --project $Project --configuration Release --output $Output
        if ($LASTEXITCODE) { throw "Cannot stage $Project" }
    }
    function Copy-EditorFixture([string] $Source, [string] $Target) {
        if (!(Test-Path -LiteralPath $Target)) { [IO.File]::Copy((Resolve-Path -LiteralPath $Source).Path, $Target) }
        return $Target
    }

    $isEffect = $Workspace -in 'Effects', 'Stack', 'Timeline'
    $plugins = switch ($Workspace) {
        'Effects'   { 'StudioDomain', 'ReelTimeline', 'DetailStack' }
        'Stack'     { 'StudioDomain', 'DetailStack' }
        'Timeline'  { 'StudioDomain', 'ReelTimeline' }
        'Materials' { 'Survey', 'Fieldcraft' }
        'Survey'    { 'Survey' }
        'Spline'    { 'Route' }
    }
    $folder = @{ Survey='Bounds'; Fieldcraft='Material'; Route='Spline';
                 StudioDomain='Effects'; ReelTimeline='Effects'; DetailStack='Effects' }
    $flags = @("--$Api")
    Stage-EditorProduct 'Tools/NGIN.Editor/NGIN.Editor.nginproj' 'build/editor/app'
    $exe = (Resolve-Path 'build/editor/app/stage/bin/NGIN.Editor.exe').Path
    foreach ($name in $plugins) {
        Stage-EditorProduct "Examples/Editor.$($folder[$name])/$name.nginproj" "build/editor/extensions/$name"
        $dll = (Resolve-Path -LiteralPath "$samples/$name/stage/plugins/$name.dll").Path
        $receipt = "$samples/$name/approved.sha256"
        if (!$NoBuild) { (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash | Set-Content -LiteralPath $receipt }
        if (!(Test-Path -LiteralPath $receipt -PathType Leaf)) { throw "Run without -NoBuild to stage $name." }
        $flags += @('--extension', $dll, (Get-Content -LiteralPath $receipt -Raw).Trim())
    }

    if ($Workspace -eq 'Spline') {
        Stage-EditorProduct 'Examples/Engine.Meadow/Engine.Meadow.nginproj' 'build/players/Engine.Meadow'
        Stage-EditorProduct 'Examples/Engine.Meadow/Meadow.Preview.nginproj' 'build/players/Meadow.Preview'
        $scene = Copy-EditorFixture 'Examples/Engine.Meadow/content/kit/mere.scene.json' "$work/mere.scene.json"
        $pack = (Resolve-Path 'build/players/Engine.Meadow/actions/generated/content.ngap').Path
        $preview = (Resolve-Path 'build/players/Meadow.Preview/stage/plugins/Meadow.Preview.dll').Path
        $flags += @('--no-landscape', '--open-view', 'spline.route', '--preview-library', $preview)
    } else {
        Stage-EditorProduct 'Examples/Engine.Scene/Engine.3D.nginproj' 'build/players/Engine.3D'
        $scene = Copy-EditorFixture 'Examples/Engine.Scene/content/grove.scene.json' "$work/grove.scene.json"
        $pack = (Resolve-Path 'build/players/Engine.3D/actions/generated/content.ngap').Path
        if ($isEffect) {
            Stage-EditorProduct 'Examples/Editor.Effects/EffectPlayer.nginproj' 'build/editor/extensions/EffectPlayer'
            $file = Copy-EditorFixture 'Examples/Editor.Effects/content/embers.effect.json' "$samples/work/embers.effect.json"
            $view = if ($Workspace -eq 'Stack') { 'detail.stack' } else { 'reel.timeline' }
            $flags += @('--document', 'studio.effect', $file, '--open-view', $view)
        } elseif ($Workspace -eq 'Materials') {
            $flags += @('--open-view', 'fieldcraft.material')
        }
    }
    $flags += @('--scene', $scene, '--pack', $pack)
    if ($Validation) { $flags += '--validation' }
    if ($Frames) { $flags += @('--frames', "$Frames") }
    if ($Capture) { $flags += @('--capture', $Capture) }
    Set-Location -LiteralPath $work
    & $exe @flags
    if ($LASTEXITCODE) { throw "Editor stopped with exit code $LASTEXITCODE" }
} finally {
    $env:CC = $previousCC
    $env:CXX = $previousCXX
    Pop-Location
}

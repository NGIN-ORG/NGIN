#requires -Version 7.0
[CmdletBinding()]
param(
    [ValidateSet('3D', '2D', 'Briar', 'Kingfisher', 'Review', 'Meadow', 'Basin', 'Mere', 'Blank', 'AfterHours', 'Sponza', 'Chapel',
                 'Bench', 'Bleed', 'Rowan', 'Weld', 'Spillway', 'Seeds', 'Dust', 'Burst', 'Shower', 'Quay', 'Mixed', 'Woodland', 'Harbor')] [string] $Scene = '3D',
    [ValidatePattern('^[a-zA-Z][a-zA-Z0-9_-]{0,47}$')] [string] $World,
    [ValidateSet('vulkan', 'd3d12')] [string] $Api = 'vulkan',
    [switch] $NoBuild,
    [switch] $Lightweight,
    [switch] $LightsPanel,
    [switch] $Verify,
    [switch] $Validation,
    [switch] $AllowSoftware,
    [ValidatePattern('^[0-9a-fA-F]{32}$')] [string] $CommandSession,
    [ValidateSet('edit', 'save', 'destructive', 'jobs')] [string[]] $Grant,
    [string] $ShaderPath,
    [uint32] $Frames = 0
)

$ErrorActionPreference = 'Stop'
if ($Scene -eq 'Blank' -and !$World) { throw 'Choose a world name with -World, for example -Scene Blank -World Northwater.' }
if ($World -and $Scene -ne 'Blank') { throw '-World requires -Scene Blank.' }
if ($Grant -and !$CommandSession) { throw 'Command grants require -CommandSession.' }
if ($CommandSession -and (!$IsWindows -or $Verify -or $Frames)) {
    throw 'Live commands need an interactive Windows editor.'
}
$previousCC = $env:CC
$previousCXX = $env:CXX
Push-Location -LiteralPath (Join-Path $PSScriptRoot '../..')
try {
    $output = Join-Path (Get-Location).Path 'build/editor'
    $workspace = Join-Path $output 'workspace.json'
    if ($IsWindows -and !$env:CC -and !$env:CXX) {
        $env:CC = 'clang-cl'
        $env:CXX = 'clang-cl'
    }
    $cli = if ($IsWindows) { './build/dev/Tools/NGIN.CLI/ngin.exe' } else { './build/dev/Tools/NGIN.CLI/ngin' }
    if (Test-Path -LiteralPath $cli -PathType Leaf) { $cli = (Resolve-Path -LiteralPath $cli).Path }
    else { $cli = (Get-Command ngin -CommandType Application -ErrorAction SilentlyContinue | Select-Object -First 1).Source }
    if (!$NoBuild) {
        if (!$cli) { throw 'Build the native ngin CLI or add it to PATH first.' }
        New-Item -ItemType Directory -Force -Path $output | Out-Null
        $data = & $cli editor workspace --workspace NGIN.ngin
        if ($LASTEXITCODE) { throw 'Workspace inspection failed' }
        $data | Set-Content -LiteralPath $workspace -Encoding utf8NoBOM
    }
    $flags = @('--workspace', $workspace, "--$Api")
    if ($CommandSession) {
        $flags += @('--commands-live', $CommandSession)
        foreach ($permission in $Grant) { $flags += "--allow-$($permission.ToLowerInvariant())" }
    }
    if ($cli) { $flags += @('--project-tools', $cli, (Get-Location).Path) }
    $grove = Join-Path $output 'briar'
    $forestRoute = $Scene -in 'Briar', 'Kingfisher', 'Review'
    $routeName = if ($forestRoute) { $Scene.ToLowerInvariant() } else { 'briar' }
    $route = Join-Path (Get-Location).Path "Examples/Engine.Forest/content/$routeName.scene.json"
    if ($forestRoute -and !$NoBuild) {
        cmake -S Examples/Engine.Forest -B $grove -G Ninja -DCMAKE_BUILD_TYPE=Release
        if ($LASTEXITCODE) { throw 'Cannot configure the Briar preview cooker' }
        cmake --build $grove --target ForestRoutePack
        if ($LASTEXITCODE) { throw 'Cannot cook the Briar route' }
        if (!$Lightweight) {
            & $cli stage --project Examples/Engine.Forest/Briar.Preview.nginproj --configuration Release --output build/editor/provider
            if ($LASTEXITCODE) { throw 'Cannot build the lit Briar preview. Use -Lightweight for the cooked editing mesh.' }
        }
    }
    $effects = $Scene -in 'Weld', 'Spillway', 'Seeds', 'Dust', 'Burst', 'Shower'
    $interior = $Scene -in 'AfterHours', 'Bench', 'Bleed'
    if ($effects -or $interior -or $Scene -in 'Quay', 'Mixed', 'Woodland', 'Harbor', 'Meadow', 'Basin', 'Mere', 'Rowan', 'Blank', 'Sponza', 'Chapel') {
        $demo = if ($Scene -in 'Quay', 'Mixed', 'Woodland', 'Harbor') { $Scene } elseif ($effects) { 'EffectsLab' } elseif ($interior) { 'AfterHours' } else { 'Meadow' }
        if (!$NoBuild -and $Scene -notin 'Quay', 'Mixed', 'Woodland', 'Harbor' -and ($effects -or $Scene -in 'Bench', 'Rowan' -or !(Test-Path 'build/m10/programs/weld.fx'))) {
            & ./Examples/Engine.EffectsLab/Stage.ps1 -Cli $cli -CookOnly
        }
        $products = Join-Path (Get-Location).Path 'build/players'
        $product = if ($Scene -eq 'Harbor') { 'Graphics.Harbor' } else { "Engine.$demo" }
        $player = Join-Path $products $product
        $preview = Join-Path $products "$demo.Preview"
        # Porto Lume builds its player geometry from recipes. Only the editor uses the marker pack.
        $packOwner = if ($Scene -eq 'Harbor') { $preview } else { $player }
        $pack = Join-Path $packOwner 'actions/generated/content.ngap'
        $manifest = if ($demo -eq 'Mixed') { 'Examples/Engine.Mixed.nginproj' } else { "Examples/$product/$product.nginproj" }
        $document = switch ($Scene) {
            'AfterHours' { 'after-hours' }
            'Quay'       { 'quay' }
            'Harbor'     { 'harbor' }
            'Mixed'      { 'island' }
            'Woodland'   { 'glen' }
            'Bench'      { 'bench' }
            'Bleed'      { 'bleed' }
            'Rowan'      { 'kit/rowan' }
            { $effects } { $Scene.ToLowerInvariant() }
            'Basin'      { 'kit/basin' }
            'Mere'       { 'kit/mere' }
            'Blank'      { "kit/world-$World" }
            'Sponza'     { 'sponza' }
            'Chapel'     { 'chapel' }
            default      { 'kit/alder' }
        }
        $course = Join-Path (Get-Location).Path "Examples/$product/content/$document.scene.json"
        $snapshot = Join-Path $output "$product.json"
        if (!$NoBuild) {
            & $cli stage --project $manifest --configuration Release --output $player
            if ($LASTEXITCODE) { throw "Cannot prepare $product" }
            $data = & $cli editor snapshot --project $manifest --configuration Release
            if ($LASTEXITCODE) { throw "Cannot inspect $product" }
            $data | Set-Content -LiteralPath $snapshot -Encoding utf8NoBOM
            if (!$Lightweight -or $Scene -eq 'Harbor') {
                & $cli stage --project "Examples/$product/$demo.Preview.nginproj" --configuration Release --output $preview
                if ($LASTEXITCODE) { throw "Cannot build $demo.Preview" }
            }
        }
        if ($Scene -eq 'Blank' -and !(Test-Path -LiteralPath $course)) {
            # Give each new recipe a persistent, independent site namespace.
            $id = [BitConverter]::ToUInt64([Guid]::NewGuid().ToByteArray(), 0)
            $blank = [ordered]@{
                version = 2
                name = $World
                meadowBasin = $true
                landscape = @{
                    world = @{ id = $id; seed = 313; base = 'level' }
                    camera = @(@{ tick = 0; x = 0; y = 16; z = 20; yaw = 0; pitch = -0.5; fov = 1.08 })
                }
                objects = @()
            }
            $stream = [IO.File]::Open($course, [IO.FileMode]::CreateNew, [IO.FileAccess]::Write)
            try {
                $bytes = [Text.Encoding]::UTF8.GetBytes(($blank | ConvertTo-Json -Depth 8))
                $stream.Write($bytes, 0, $bytes.Length)
            } finally { $stream.Dispose() }
        }
        if ($Scene -in 'Blank', 'Mere', 'Rowan' -and !$Verify) { $flags += '--terrain-layout' }
        $dimension = if ($Scene -eq 'Woodland') { '--extra-2d' } else { '--extra-3d' }
        $flags += @($dimension, $course, $pack)
        # A newly authored world is a loose document beside the kit. It can
        # use the pack without claiming to be a registered Stage input.
        if ($Scene -ne 'Blank' -and (Test-Path -LiteralPath $snapshot -PathType Leaf)) {
            $flags += @('--extra-project', $snapshot, $player)
        }
        # Verification also exercises the ordinary mesh editor after unloading
        # the provider. Keep Grove as that fallback for a transform-only scene.
        if (!$Verify -or $Scene -in 'Meadow', 'Basin') { $flags += '--open-extra' }
        if (!$Lightweight) {
            $module = if ($IsWindows) { "$demo.Preview.dll" } else { "$demo.Preview.so" }
            $flags += @('--preview-library', (Join-Path $preview "stage/plugins/$module"))
        }
    } elseif (Test-Path -LiteralPath "$grove/briar.ngap") {
        $flags += @('--extra-3d', $route, "$grove/briar.ngap")
        $forest = Join-Path $output 'Engine.Forest.json'
        if (!$NoBuild) {
            $data = & $cli editor snapshot --project Examples/Engine.Forest/Engine.Forest.nginproj --configuration Release
            if ($LASTEXITCODE) { throw 'Cannot inspect Engine.Forest' }
            $data | Set-Content -LiteralPath $forest -Encoding utf8NoBOM
        }
        if (Test-Path -LiteralPath $forest -PathType Leaf) {
            $flags += @('--extra-project', $forest, (Join-Path (Get-Location).Path 'build/players/Engine.Forest'))
        }
        if ($forestRoute) {
            $flags += '--open-extra'
            if (!$Lightweight) {
                $plugins = Join-Path $output 'provider/stage/plugins'
                $names = if ($IsWindows) { 'Briar.Preview.dll' } else { 'Briar.Preview.so', 'libBriar.Preview.so' }
                $module = $names | ForEach-Object { Join-Path $plugins $_ } |
                    Where-Object { Test-Path -LiteralPath $_ -PathType Leaf } | Select-Object -First 1
                if (!$module) { throw 'Run Open-Editor.ps1 -Scene Briar to stage the lit view or pass -Lightweight.' }
                $flags += @('--preview-library', $module)
            }
        }
    } elseif ($forestRoute) {
        throw 'Run Open-Editor.ps1 -Scene Briar to cook the route first.'
    }
    foreach ($name in 'Engine.3D', 'Engine.2D') {
        $file = Join-Path $output "$name.json"
        if (!$NoBuild) {
            $manifest = "Examples/Engine.Scene/$name.nginproj"
            & $cli stage --project $manifest --configuration Release --output "build/players/$name"
            if ($LASTEXITCODE) { throw "Cannot stage $name" }
            $data = & $cli editor snapshot --project $manifest --configuration Release
            if ($LASTEXITCODE) { throw "Cannot inspect $name" }
            $data | Set-Content -LiteralPath $file -Encoding utf8NoBOM
        }
        $flags += @('--product', $file)
    }
    if ($Scene -eq '2D') { $flags += '--2d' }
    if ($Validation) { $flags += '--validation' }
    if ($LightsPanel) { $flags += '--lights-panel' }
    if ($ShaderPath) { $flags += @('--shader-path', (Resolve-Path -LiteralPath $ShaderPath).Path) }
    if ($AllowSoftware) { $flags += '--allow-software' }
    if ($Verify) { $flags += '--verify' }
    if ($Frames) { $flags += @('--frames', "$Frames") }
    if ($CommandSession -and !$NoBuild) {
        & $cli stage --project Tools/NGIN.Editor/NGIN.Editor.nginproj --configuration Release --output build/editor/app
        if ($LASTEXITCODE) { throw 'Cannot prepare the paired editor' }
    }
    if ($NoBuild -or $CommandSession) {
        $stage = Join-Path $output 'app/stage'
        $app = Join-Path $stage $(if ($IsWindows) { 'bin/NGIN.Editor.exe' } else { 'bin/NGIN.Editor' })
        foreach ($path in $app, $workspace, "$output/Engine.3D.json", "$output/Engine.2D.json") {
            if (!(Test-Path -LiteralPath $path -PathType Leaf)) {
                throw "Missing $path. Run Open-Editor.ps1 without -NoBuild to prepare the editor."
            }
        }
        Push-Location -LiteralPath $stage
        try { & $app @flags }
        finally { Pop-Location }
    } else {
        & $cli run --project Tools/NGIN.Editor/NGIN.Editor.nginproj --configuration Release --output build/editor/app -- @flags
    }
    if ($LASTEXITCODE) { throw "Editor exited with code $LASTEXITCODE" }
}
finally {
    Pop-Location
    $env:CC = $previousCC
    $env:CXX = $previousCXX
}

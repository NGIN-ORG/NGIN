#requires -Version 7.0

[CmdletBinding()]
param(
    [ValidateSet('weld','spillway','seeds','dust','burst')] [string] $Scene='weld',
    [ValidateSet('Studio','Inspect','Both')] [string] $Mode='Studio',
    [ValidateSet('d3d12','vulkan')] [string] $Api='d3d12',
    [ValidateSet('Stack','Graph','Budget')] [string] $Tab='Stack',
    [string] $Document,
    [string] $HostExe,
    [switch] $External,
    [switch] $NoBuild,
    [switch] $Validation,
    [switch] $Single,
    [uint32] $Frames=0,
    [string] $Capture
)

# Approvals are for these local, reviewed sample products only. Keep the
# host frozen when building external plugins against a copied SDK.
$ErrorActionPreference='Stop'
if (!$IsWindows) { throw 'Effects Studio currently targets Windows.' }
if ($Frames -and $Capture) { throw 'Choose a frame limit or capture.' }
if ($Capture) { $Capture=[IO.Path]::GetFullPath($Capture,(Get-Location).Path) }
if ($HostExe) { $HostExe=(Resolve-Path -LiteralPath $HostExe).Path }
if ($Document) { $Document=(Resolve-Path -LiteralPath $Document).Path }
$oldTab=$env:NGIN_FLUX_TAB
$oldCC=$env:CC
$oldCXX=$env:CXX
Push-Location -LiteralPath "$PSScriptRoot/../.."
try {
    $root=(Get-Location).Path
    $build="$root/build/m10-studio"
    $cli="$root/build/dev/Tools/NGIN.CLI/ngin.exe"
    if (!$env:CC -and !$env:CXX) { $env:CC='clang-cl'; $env:CXX='clang-cl' }
    function Stage-StudioProduct([string] $Project,[string] $Directory) {
        & $cli stage --project $Project --configuration Release --output $Directory
        if ($LASTEXITCODE) { throw "Cannot stage $Project" }
    }
    function Copy-StudioFixture([string] $Source,[string] $Destination) {
        if (!(Test-Path -LiteralPath $Destination)) {
            [IO.File]::Copy((Resolve-Path -LiteralPath $Source).Path,$Destination)
        }
    }

    $work="$build/work/$Mode"
    New-Item -ItemType Directory -Force -Path $work | Out-Null
    if (!$External -and !$NoBuild) {
        if (!$HostExe) { Stage-StudioProduct 'Tools/NGIN.Editor/NGIN.Editor.nginproj' 'build/editor/app' }
        Stage-StudioProduct 'Examples/Engine.Scene/Engine.3D.nginproj' 'build/players/Engine.3D'
    }
    if (!$HostExe) { $HostExe=(Resolve-Path 'build/editor/app/stage/bin/NGIN.Editor.exe').Path }
    $pack=(Resolve-Path 'build/players/Engine.3D/actions/generated/content.ngap').Path
    $hostHash=(Get-FileHash -LiteralPath $HostExe).Hash
    $dst=if ($External) { "$build/external" } else { $build }
    $all='FluxDomain','FluxStudio','GaugeInspector'
    if ($External -and !$NoBuild) {
        # Fresh, isolated source tree. No include or library path returns to NGIN.
        $id=[guid]::NewGuid().ToString('N')
        $tmp=[IO.Path]::Join([IO.Path]::GetTempPath(),"NGIN-Studio-$id")
        $binary="$dst/test-$id"
        New-Item -ItemType Directory -Path "$tmp/src/tests","$tmp/sdk/NGIN/Editor","$tmp/content" -Force | Out-Null
        New-Item -ItemType Directory -Path $dst -Force | Out-Null
        Copy-Item -LiteralPath 'Packages/NGIN.Effects/include/NGIN/Effects' -Destination "$tmp/sdk/NGIN" -Recurse
        Copy-Item -LiteralPath 'Packages/NGIN.Editor/include/NGIN/Editor/Extension.hpp' -Destination "$tmp/sdk/NGIN/Editor"
        foreach ($file in 'Domain.cpp','Studio.cpp','Gauge.cpp','Canvas.hpp','Inspector.hpp','Preview.hpp',
                 'Session.hpp','Timeline.hpp','CMakeLists.txt','tests/StudioTests.cpp') {
            Copy-Item -LiteralPath "$PSScriptRoot/$file" -Destination "$tmp/src/$file"
        }
        foreach ($file in 'weld','spillway') {
            Copy-Item -LiteralPath "Examples/Engine.Effects/content/$file.effect.json" -Destination "$tmp/content"
        }
        $cfg=@("-DCMAKE_CXX_COMPILER=$env:CXX",'-DCMAKE_BUILD_TYPE=Release',"-DNGIN_EDITOR_SDK=$tmp/sdk",
               "-DNGIN_EFFECTS_SDK=$tmp/sdk","-DNGIN_EFFECTS_SAMPLES=$tmp/content")
        cmake -S "$tmp/src" -B $binary -G Ninja @cfg
        if ($LASTEXITCODE) { throw 'External configure failed' }
        cmake --build $binary --parallel 3
        if ($LASTEXITCODE) { throw 'External build failed' }
        ctest --test-dir $binary --output-on-failure
        if ($LASTEXITCODE) { throw 'External tests failed' }
        foreach ($name in $all) {
            Copy-Item -LiteralPath "$binary/$name.dll" -Destination "$dst/$name.dll"
        }
        "External source at $tmp, binaries at $binary"
    }
    $flags=@("--$Api",'--scene',"$work/grove.scene.json",'--pack',$pack)
    Copy-StudioFixture 'Examples/Engine.Scene/content/grove.scene.json' "$work/grove.scene.json"
    foreach ($name in $all) {
        if (!$NoBuild -and !$External) {
            Stage-StudioProduct "Examples/Editor.EffectsStudio/$name.nginproj" "$build/$name"
        }
        $dll=if ($External) { "$dst/$name.dll" } else { "$build/$name/stage/plugins/$name.dll" }
        $receipt="$dst/$name.sha256"
        if (!$NoBuild) { (Get-FileHash -LiteralPath $dll).Hash | Set-Content -LiteralPath $receipt }
        if (($Mode -eq 'Studio' -and $name -eq 'GaugeInspector') -or
            ($Mode -eq 'Inspect' -and $name -eq 'FluxStudio')) { continue }
        $flags+=@('--extension',[IO.Path]::GetFullPath($dll),(Get-Content -LiteralPath $receipt -Raw).Trim())
    }
    if ($Document) {
        $flags+=@('--document','fx.system',$Document)
    } else {
        $samples=@($Scene)
        if (!$Single) {
            if ($Scene -eq 'weld') { $samples+='spillway' } else { $samples+='weld' }
        }
        foreach ($sample in $samples) {
            Copy-StudioFixture "Examples/Engine.Effects/content/$sample.effect.json" "$build/work/$sample.json"
            $flags+=@('--document','fx.system',"$build/work/$sample.json")
        }
    }
    $view=if ($Mode -eq 'Inspect') { 'gauge.rates' } else { 'flux.timeline' }
    $flags+=@('--open-view',$view)
    if ($Validation) { $flags+='--validation' }
    if ($Frames) { $flags+=@('--frames',"$Frames") }
    if ($Capture) { $flags+=@('--capture',$Capture) }
    if ((Get-FileHash -LiteralPath $HostExe).Hash -ne $hostHash) { throw 'Host changed during staging' }
    Set-Location -LiteralPath $work
    $env:NGIN_FLUX_TAB=$Tab.ToLowerInvariant()
    & $HostExe @flags
    if ($LASTEXITCODE) { throw "Editor exited with code $LASTEXITCODE" }
} finally {
    $env:NGIN_FLUX_TAB=$oldTab
    $env:CC=$oldCC
    $env:CXX=$oldCXX
    Pop-Location
}

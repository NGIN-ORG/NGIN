# Run in a Windows x64 developer PowerShell session with clang-cl available.
[CmdletBinding()]
param([string] $Cli = 'build/dev/Tools/NGIN.CLI/ngin.exe', [switch] $CookOnly)
$ErrorActionPreference = 'Stop'
Push-Location (Resolve-Path "$PSScriptRoot/../..")
try {
    $oldCC = $env:CC
    $oldCXX = $env:CXX
    $env:CC = 'clang-cl'
    $env:CXX = 'clang-cl'
    $root = 'build/m10'
    & $Cli stage --project Examples/Engine.Effects/EffectCook.nginproj --configuration Release --output "$root/cook"
    if ($LASTEXITCODE) { throw 'Effect cooker stage failed' }
    $null = New-Item -ItemType Directory -Force "$root/programs"
    foreach ($effect in 'weld','spillway','seeds','dust','burst') {
        & "$root/cook/stage/bin/EffectCook.exe" --cook "Examples/Engine.Effects/content/$effect.effect.json" "$root/programs/$effect.fx"
        if ($LASTEXITCODE) { throw "Cook failed for $effect" }
    }
    & "$root/cook/stage/bin/EffectCook.exe" --cook "Examples/Engine.EffectsLab/content/shower.effect.json" "$root/programs/shower.fx"
    if ($LASTEXITCODE) { throw 'Shower cook failed' }
    if ($CookOnly) { return }
    & $Cli stage --project Examples/Engine.EffectsLab/Engine.EffectsLab.nginproj --configuration Release --output 'build/players/Engine.EffectsLab'
    if ($LASTEXITCODE) { throw 'Effects player stage failed' }
} finally {
    $env:CC = $oldCC
    $env:CXX = $oldCXX
    Pop-Location
}

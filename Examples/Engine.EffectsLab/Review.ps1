#requires -Version 7.0
# Run the already-staged Windows review from any working directory.
[CmdletBinding()]
param(
    [Parameter(Position=0)]
    [ValidateSet('Studio','Gauge','AfterHours','Rowan','Spillway','Weld','Burst','Seeds','Dust','Shower')]
    [string]$Demo = 'Studio',
    [string]$Capture,
    [switch]$Validation
)
$ErrorActionPreference = 'Stop'
if ($Capture) { $Capture = [IO.Path]::GetFullPath($Capture, (Get-Location).Path) }
Push-Location -LiteralPath "$PSScriptRoot/../.."
try {
    if ($Demo -in 'Studio','Gauge') {
        $mode = if ($Demo -eq 'Studio') { 'Studio' } else { 'Inspect' }
        & ./Examples/Editor.EffectsStudio/Open-Studio.ps1 -NoBuild -Mode $mode -Single:($Demo -eq 'Gauge') -Capture $Capture -Validation:$Validation
        return
    }
    $player = './build/players/Engine.EffectsLab/stage/bin/Engine.EffectsLab.exe'
    $flags = @()
    switch ($Demo) {
        'AfterHours' {
            $player = './build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
            $flags = @('--bench','--aa','quality','--effects','build/m10/programs')
            if ($Capture) { $flags += @('--frames','2') }
        }
        'Rowan' {
            $player = './build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe'
            $flags = @('--d3d12','--world','sector','--scene','Examples/Engine.Meadow/content/kit/mere.scene.json',
                       '--gi','surface','--effects','build/m10/programs')
            if ($Capture) { $flags += @('--time','0.92') }
        }
        default { $flags = @('--document',"Examples/Engine.EffectsLab/content/$($Demo.ToLowerInvariant()).scene.json") }
    }
    if ($Validation) { $flags += '--validation' }
    if ($Capture) { $flags += @('--capture',$Capture) }
    if (!(Test-Path -LiteralPath $player -PathType Leaf)) {
        throw "Stage $player first. See Examples/Engine.EffectsLab/README.md"
    }
    & $player @flags
    if ($LASTEXITCODE) { throw "$Demo exited with code $LASTEXITCODE" }
} finally {
    Pop-Location
}

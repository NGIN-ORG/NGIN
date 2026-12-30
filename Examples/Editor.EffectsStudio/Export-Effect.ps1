#requires -Version 7.0

[CmdletBinding(DefaultParameterSetName='Sample')]
param(
    [Parameter(ParameterSetName='Sample')]
    [ValidateSet('weld','spillway','seeds','dust','burst')] [string] $Scene='weld',
    [Parameter(ParameterSetName='File',Mandatory)] [string] $Document,
    [string] $Destination,
    [string] $Cooker="$PSScriptRoot/../../build/m10/cook/stage/bin/EffectCook.exe"
)

# Only read the saved file. A running editor can still own an in-memory draft.
$ErrorActionPreference='Stop'
$root="$PSScriptRoot/../../build/m10-studio"
if (!(Test-Path -LiteralPath $Cooker -PathType Leaf)) {
    throw 'Stage the cooker and player with Examples/Engine.EffectsLab/Stage.ps1 first.'
}
if (!$Document) { $Document="$root/work/$Scene.json" }
$source=(Resolve-Path -LiteralPath $Document).Path
if (Test-Path -LiteralPath "$source.ngin-recover") {
    throw "Unsaved edits found. Save or recover $source in the editor first."
}
if (!$Destination) {
    $export=New-Item -ItemType Directory -Force -Path "$root/programs"
    $Destination=[IO.Path]::Join($export.FullName,([IO.Path]::GetFileNameWithoutExtension($source)+'.fx'))
}
$path=[IO.Path]::GetFullPath($Destination,(Get-Location).Path)
if ([IO.Path]::GetExtension($path) -ne '.fx') { throw 'Use an .fx output file.' }
& $Cooker --cook $source $path | Out-Host
if ($LASTEXITCODE) { throw 'Effect export failed.' }
$path

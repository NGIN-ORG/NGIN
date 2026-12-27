#requires -Version 7.0
[CmdletBinding()]
param(
    [ValidateSet('3D', '2D')] [string] $Scene = '3D',
    [ValidateSet('vulkan', 'd3d12')] [string] $Api = 'vulkan',
    [switch] $Verify,
    [switch] $Validation,
    [switch] $AllowSoftware,
    [uint32] $Frames = 0
)

$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath (Join-Path $PSScriptRoot '../..')
try {
    $cli = if ($IsWindows) { './build/dev/Tools/NGIN.CLI/ngin.exe' } else { './build/dev/Tools/NGIN.CLI/ngin' }
    if (!(Test-Path -LiteralPath $cli)) { $cli = (Get-Command ngin -CommandType Application).Source }

    $output = (New-Item -ItemType Directory -Force -Path 'build/editor').FullName
    $workspace = Join-Path $output 'workspace.json'
    $data = & $cli editor workspace --workspace NGIN.ngin
    if ($LASTEXITCODE) { throw 'Workspace inspection failed' }
    $data | Set-Content -LiteralPath $workspace -Encoding utf8NoBOM
    $flags = @('--workspace', $workspace, "--$Api")
    foreach ($name in 'Engine.3D', 'Engine.2D') {
        $manifest = "Examples/Engine.Scene/$name.nginproj"
        & $cli stage --project $manifest --configuration Release --output "build/players/$name"
        if ($LASTEXITCODE) { throw "Cannot stage $name" }
        $file = Join-Path $output "$name.json"
        $data = & $cli editor snapshot --project $manifest --configuration Release
        if ($LASTEXITCODE) { throw "Cannot inspect $name" }
        $data | Set-Content -LiteralPath $file -Encoding utf8NoBOM
        $flags += @('--product', $file)
    }
    if ($Scene -eq '2D') { $flags += '--2d' }
    if ($Validation) { $flags += '--validation' }
    if ($AllowSoftware) { $flags += '--allow-software' }
    if ($Verify) { $flags += '--verify' }
    if ($Frames) { $flags += @('--frames', "$Frames") }
    & $cli run --project Tools/NGIN.Editor/NGIN.Editor.nginproj --configuration Release --output build/editor/app -- @flags
    if ($LASTEXITCODE) { throw "Editor exited with code $LASTEXITCODE" }
}
finally {
    Pop-Location
}

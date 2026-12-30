# Run in a Visual Studio developer PowerShell after staging Engine.Meadow.
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '../../..')
try {
    $out = 'build/directed-checks'
    $src = 'Examples/Engine.Meadow/src'
    $tests = 'Examples/Engine.Meadow/tests'
    $null = New-Item -ItemType Directory -Force $out
    $packages = 'build/players/Engine.Meadow/cmake/packages'
    $libs = @(Get-ChildItem "$packages/*/_ngin_base/NGINBase*.lib", "$packages/*/NGIN.Scene.lib", "$packages/*/NGIN.Assets.lib" |
        Where-Object { $_.BaseName -in @('NGINBaseFoundation', 'NGINBaseSerialization', 'NGIN.Scene', 'NGIN.Assets') } |
        ForEach-Object { $_.FullName })
    if ($libs.Count -ne 4) { throw 'Stage Engine.Meadow in Release with clang-cl first.' }
    $flags = @('/nologo', '/std:c++latest', '/O2', '/EHsc', '/MD', '/DNDEBUG', '-fuse-ld=lld',
        '/DNGIN_BASE_CAPTURE_EXCEPTION_STACKTRACE=0', '/DNOMINMAX', "/I$src", '/IDependencies/NGIN/NGIN.Base/include',
        '/IPackages/NGIN.Renderer.Terrain/include', '/IPackages/NGIN.Graphics/include', '/IPackages/NGIN.Scene/include',
        '/IPackages/NGIN.Assets/include', '/IPackages/NGIN.Renderer.Lighting/include')
    & clang-cl @flags "$tests/Generation.cpp" "/Fo$out/" "/Fe$out/Generation.exe"
    if ($LASTEXITCODE) { throw 'Cannot compile generation fixture' }
    & "$out/Generation.exe"
    if ($LASTEXITCODE) { throw 'Generation fixture failed' }
    & clang-cl @flags "$tests/Directed.cpp" "$src/Basin.cpp" "$src/Canopy.cpp" @libs "/Fo$out/" "/Fe$out/Directed.exe"
    if ($LASTEXITCODE) { throw 'Cannot compile the scene and terrain checks' }
    & "$out/Directed.exe"
    if ($LASTEXITCODE) { throw 'Scene and terrain checks failed' }
}
finally {
    Pop-Location
}

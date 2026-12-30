# Run after staging Engine.Meadow in Release with clang-cl.
[CmdletBinding()]
param()

$ErrorActionPreference = 'Stop'
Push-Location (Join-Path $PSScriptRoot '../../..')
try {
    $out = 'build/world-cook-checks'
    $src = 'Examples/Engine.Meadow/src'
    $tests = 'Examples/Engine.Meadow/tests'
    $null = New-Item -ItemType Directory -Force $out
    $libs = @(Get-ChildItem 'build/players/Engine.Meadow/cmake/packages/*/_ngin_base/NGINBase*.lib' |
        Where-Object { $_.BaseName -in @('NGINBaseIO', 'NGINBaseIORuntime', 'NGINBaseExecution', 'NGINBaseFoundation') } |
        ForEach-Object { $_.FullName })
    if ($libs.Count -ne 4) { throw 'Stage Engine.Meadow in Release with clang-cl first.' }
    $flags = @('/nologo', '/std:c++latest', '/O2', '/EHsc', '/MD', '/DNDEBUG', '-fuse-ld=lld',
        '/DNGIN_BASE_CAPTURE_EXCEPTION_STACKTRACE=0', '/DNOMINMAX', "/I$src", '/IDependencies/NGIN/NGIN.Base/include')
    # No Scene headers, engine libraries, editor or world generator on this link.
    & clang-cl @flags "$tests/BakedPlayer.cpp" "$src/BakedWorld.cpp" "/Fo$out/" "/Fe$out/BakedPlayer.exe"
    if ($LASTEXITCODE) { throw 'Standalone reader introduced a dependency' }

    $flags += @('/IPackages/NGIN.Renderer.Terrain/include', '/IPackages/NGIN.Graphics/include', '/IPackages/NGIN.Scene/include',
        '/IPackages/NGIN.Assets/include', '/IPackages/NGIN.Renderer.Lighting/include')
    & clang-cl @flags "$tests/WorldCookTest.cpp" "$out/BakedWorld.obj" "$src/WorldCook.cpp" "$src/Basin.cpp" `
        "$src/Canopy.cpp" "$src/TileStream.cpp" @libs Synchronization.lib "/Fo$out/" "/Fe$out/WorldCookTest.exe"
    if ($LASTEXITCODE) { throw 'Cannot compile world cook checks' }
    $parent = (Resolve-Path -LiteralPath $out).Path
    $work = Join-Path $parent ([guid]::NewGuid().ToString('N'))
    try {
        & "$out/WorldCookTest.exe" $work
        if ($LASTEXITCODE) { throw 'World cook checks failed' }
        $summary = & "$out/BakedPlayer.exe" (Join-Path $work 'test.ngworld')
        if ($LASTEXITCODE -or $summary -notmatch 'height 5 m, .*1 authored') {
            throw 'Standalone player could not load the edited world'
        }
        Write-Output $summary
    }
    finally {
        if ((Test-Path -LiteralPath $work) -and (Resolve-Path -LiteralPath $work).Path -eq $work -and
            (Split-Path -Parent $work) -eq $parent) {
            Remove-Item -LiteralPath $work -Recurse -Force
        }
    }
}
finally {
    Pop-Location
}

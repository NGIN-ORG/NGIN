# Run from a Visual Studio developer PowerShell after staging Engine.Meadow.
[CmdletBinding()]
param([string] $Film)

$ErrorActionPreference = 'Stop'
if ($Film) { $Film = (Resolve-Path -LiteralPath $Film).Path }
Push-Location (Join-Path $PSScriptRoot '../../..')
try {
    $out = 'build/basin-checks'
    $src = 'Examples/Engine.Meadow/src'
    $tests = 'Examples/Engine.Meadow/tests'
    $null = New-Item -ItemType Directory -Force $out
    $libs = @(Get-ChildItem 'build/players/Engine.Meadow/cmake/packages/*/_ngin_base/NGINBase*.lib' |
        Where-Object { $_.BaseName -in @('NGINBaseExecution', 'NGINBaseFoundation') } |
        ForEach-Object { $_.FullName })
    if ($libs.Count -ne 2) { throw 'Stage Engine.Meadow in Release with clang-cl first.' }

    $flags = @('/nologo', '/std:c++latest', '/O2', '/EHsc', '/MD', '/DNDEBUG', '-fuse-ld=lld',
        '/DNGIN_BASE_CAPTURE_EXCEPTION_STACKTRACE=0', '/DNOMINMAX', "/I$src",
        '/IDependencies/NGIN/NGIN.Base/include', '/IPackages/NGIN.Renderer.Terrain/include', '/IPackages/NGIN.Graphics/include',
        '/IPackages/NGIN.Scene/include', '/IPackages/NGIN.Assets/include',
        '/IPackages/NGIN.Renderer.Lighting/include')
    # Give the implementation its own name to avoid colliding with tests/Basin.cpp.
    & clang-cl @flags /c "$src/Basin.cpp" "/Fo$out/Terrain.obj"
    if ($LASTEXITCODE) { throw 'Cannot compile Basin.cpp' }
    & clang-cl @flags /c "$src/Canopy.cpp" "$src/TileStream.cpp" "$src/BakedWorld.cpp" "/Fo$out/"
    if ($LASTEXITCODE) { throw 'Cannot compile streaming inputs' }

    $programs = [ordered]@{
        TileMesh = @()
        Basin = @("$out/Terrain.obj")
        Population = @("$out/Terrain.obj", "$out/Canopy.obj")
        Coverage = @("$out/Terrain.obj", "$out/Canopy.obj", "$out/TileStream.obj", "$out/BakedWorld.obj", 'Synchronization.lib') + $libs
        Edits = @("$out/Terrain.obj", "$out/Canopy.obj", "$out/TileStream.obj", "$out/BakedWorld.obj", 'Synchronization.lib') + $libs
        Survey = @("$out/Terrain.obj", "$out/Canopy.obj")
    }
    if ($Film) { $programs['Continuity'] = @() }
    foreach ($name in $programs.Keys) {
        $objects = $programs[$name]
        $exe = "$out/$name.exe"
        & clang-cl @flags "$tests/$name.cpp" @objects "/Fo$out/" "/Fe$exe"
        if ($LASTEXITCODE) { throw "Cannot compile $name" }
        if ($name -eq 'Survey') { & $exe "$out/atlas.ppm" }
        elseif ($name -eq 'Continuity') { & $exe $Film }
        else { & $exe }
        if ($LASTEXITCODE) { throw "$name failed" }
    }
}
finally {
    Pop-Location
}

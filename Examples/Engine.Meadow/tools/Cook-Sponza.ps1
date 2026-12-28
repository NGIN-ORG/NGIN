# Windows developer shell. The staged demo only reads the offline binary.
[CmdletBinding()]
param(
    [string]$Cache = "$PSScriptRoot/../../../build/sponza-cook",
    [string]$Output = "$PSScriptRoot/../content"
)
$ErrorActionPreference = 'Stop'
New-Item -ItemType Directory -Force $Cache, $Output | Out-Null
$archive = Join-Path $Cache 'sponza.zip'
if (!(Test-Path -LiteralPath $archive)) {
    Invoke-WebRequest 'https://casual-effects.com/g3d/data10/common/model/crytek_sponza/sponza.zip' -OutFile $archive
}
if ((Get-FileHash -LiteralPath $archive).Hash -ne 'DA005CBEE0BE2DF2ABC8513F3CEB61BCB6F69AAC112BABCD9C00169A27C2770C') {
    throw 'Check the source revision of Sponza before extraction'
}
$source = Join-Path $Cache 'source'
Expand-Archive -LiteralPath $archive -DestinationPath $source -Force
$compiler = Join-Path $Cache 'SponzaCook.exe'
$temporary = Join-Path $Cache 'sponza.tmp'
Push-Location $Cache
try {
    & clang-cl /std:c++latest /O2 /EHsc "$PSScriptRoot/SponzaCook.cpp" "$PSScriptRoot/../src/Sponza.cpp" /FeSponzaCook.exe /link windowscodecs.lib ole32.lib
    if ($LASTEXITCODE) { throw 'SponzaCook compilation failed' }
} finally { Pop-Location }
& $compiler $source $temporary
if ($LASTEXITCODE) { throw 'SponzaCook failed' }
Copy-Item -LiteralPath $temporary -Destination (Join-Path $Output 'sponza.bin')

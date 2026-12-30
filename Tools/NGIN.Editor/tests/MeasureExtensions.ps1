#requires -Version 7.0
# Run in a Windows x64 VS developer shell after staging the Effects sample.
[CmdletBinding()]
param([ValidateRange(1, 10)] [int] $Pairs = 2)
$ErrorActionPreference = 'Stop'
Push-Location -LiteralPath (Join-Path $PSScriptRoot '../../..')
try {
    $bin = (Resolve-Path 'build/editor/app/stage/bin/NGIN.Editor.exe').Path
    $scene = (Resolve-Path 'Examples/Engine.Scene/content/grove.scene.json').Path
    $pack = (Resolve-Path 'build/players/Engine.3D/actions/generated/content.ngap').Path
    $sdk = (Resolve-Path 'Packages/NGIN.Editor/include').Path
    $scratch = New-Item -ItemType Directory -Force -Path 'build/editor/measure-extensions'
    $dll = Join-Path $scratch 'Probe.dll'
    $source = Join-Path $scratch 'Probe.cpp'
    # Keep the inspector and scene visible. Use the same DLL in both extension runs.
    @'
#include <NGIN/Editor/Extension.hpp>
#include <cstdlib>
#include <cstdio>
using namespace NGIN::Editor::SDK;
namespace
{
    unsigned paints{};
    bool Draw(const Frame& f) noexcept
    {
        if (f.event != Event::Paint) return false;
        static const bool active = [] {
            size_t length{};
            return !getenv_s(&length,nullptr,0,"NGIN_TEST_CANVAS") && length > 1;
        }();
        if (!active) return false;
        static unsigned char pixels[144][256][4]{};
        for (auto& row : pixels)
            for (auto& px : row)
            {
                px[1] = static_cast<unsigned char>(paints);
                px[3] = 255;
            }
        if (f.image(f.canvas, 8, 8, 256, 144, 256, 144, &pixels[0][0][0])) ++paints;
        return true;
    }
    constexpr View Views[]{{"measure.canvas","Measure",Draw,Overlay}};
    constexpr Extension Probe{.id="measure",.version="1",.views=Views,.viewCount=1,
                              .stop=[]() noexcept { std::printf("uploads=%u\n",paints); }};
}
NGIN_EDITOR_EXTENSION(Probe)
'@ | Set-Content -LiteralPath $source -Encoding utf8NoBOM
    clang-cl /nologo /std:c++latest /O2 /MD /DNDEBUG /LD /EHsc "/I$sdk" "/Fo$scratch/Probe.obj" "/Fe$dll" $source /link "/IMPLIB:$scratch/Probe.lib" | Out-Host
    if ($LASTEXITCODE) { throw 'Probe compilation failed.' }
    $pin = (Get-FileHash -LiteralPath $dll).Hash
    function Measure-EditorRun([string] $Variant, [bool] $Headless) {
        $info = [Diagnostics.ProcessStartInfo]::new($bin)
        $info.WorkingDirectory = $scratch.FullName
        $info.UseShellExecute = $false
        $info.RedirectStandardInput = $true
        $info.RedirectStandardOutput = $true
        $info.Environment.Remove('NGIN_TEST_CANVAS') | Out-Null
        foreach ($arg in '--scene', $scene, '--pack', $pack) { $info.ArgumentList.Add($arg) }
        if ($Variant -ne 'Base') {
            foreach ($arg in '--extension', $dll, $pin) { $info.ArgumentList.Add($arg) }
            if ($Variant -eq 'Canvas') { $info.Environment['NGIN_TEST_CANVAS'] = '1' }
        }
        if ($Headless) { $info.ArgumentList.Add('--commands') }
        else { $info.ArgumentList.Add('--d3d12'); $info.ArgumentList.Add('--verify-edit') }
        $clock = [Diagnostics.Stopwatch]::StartNew()
        $process = [Diagnostics.Process]::Start($info)
        try {
            if ($Headless) {
                $process.StandardInput.WriteLine('{"command":"editor.state","arguments":{}}')
                $line = $process.StandardOutput.ReadLineAsync().WaitAsync([TimeSpan]::FromSeconds(15)).Result
                $ready = $clock.Elapsed.TotalMilliseconds
                if (!$line -or !($line | ConvertFrom-Json).ok) { throw 'No state reply.' }
                $process.StandardInput.WriteLine('{"command":"editor.commands","arguments":{}}')
                $catalog = $process.StandardOutput.ReadLineAsync().WaitAsync([TimeSpan]::FromSeconds(15)).Result
                $page = $catalog | ConvertFrom-Json
                if (!$page.ok -or $page.result.nextOffset) { throw 'Expected a single read-only catalog page.' }
                $private = $process.PrivateMemorySize64
                $clock.Restart()
            }
            $process.StandardInput.Close()
            $output = $process.StandardOutput.ReadToEndAsync()
            if (!$process.WaitForExit(90000) -or $process.ExitCode) { throw "Editor failed in $Variant" }
            $clock.Stop()
            if ($Headless) {
                return [ordered]@{
                    readyMs = [math]::Round($ready, 3)
                    exitMs = [math]::Round($clock.Elapsed.TotalMilliseconds, 3)
                    privateBytes = $private
                    readCommands = $page.result.commands.Count
                    replyBytes = [Text.Encoding]::UTF8.GetByteCount($catalog)
                }
            }
            $result = $output.Result
            if ($result -notmatch '(\d+) samples, p50 ([\d.]+) ms, p95 ([\d.]+) ms') { throw $result }
            $data = [ordered]@{ samples = [int]$Matches[1]; p50Ms = [double]$Matches[2]; p95Ms = [double]$Matches[3] }
            if ($Variant -ne 'Base') {
                if ($result -notmatch 'uploads=(\d+)') { throw $result }
                $data.uploads = [int]$Matches[1]
                if (($Variant -eq 'Canvas') -ne ($data.uploads -gt 0)) { throw $result }
            }
            return $data
        } finally {
            if (!$process.HasExited) { $process.Kill(); $process.WaitForExit() }
            $process.Dispose()
        }
    }
    $runs = foreach ($i in 1..$Pairs) {
        $order = if ($i % 2) { 'Base','Idle','Canvas' } else { 'Canvas','Idle','Base' }
        foreach ($name in $order) {
            [ordered]@{ run = $i; variant = $name; headless = Measure-EditorRun $name $true; window = Measure-EditorRun $name $false }
        }
    }
    [ordered]@{ editor = (Get-FileHash $bin).Hash; scene = (Get-FileHash $scene).Hash; runs = $runs } | ConvertTo-Json -Depth 5
} finally {
    Pop-Location
}

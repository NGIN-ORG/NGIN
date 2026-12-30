#requires -Version 7.0
[CmdletBinding()]
param(
    [string] $Cli = 'ngin',
    [string] $Checkout = (Join-Path $PSScriptRoot '../..'),
    [string] $Destination = (Join-Path ([IO.Path]::GetTempPath()) "NGIN review $([guid]::NewGuid())"),
    [switch] $IncludeScenePlayers,
    [switch] $TestOnly
)

# Work in a new directory so damaged test inputs never touch a developer's files.
$ErrorActionPreference = 'Stop'
if (!$IsWindows) { throw 'The packaged-player verifier currently targets Windows.' }
$Destination = [IO.Path]::GetFullPath($Destination)
if (Test-Path -LiteralPath $Destination) { throw "Choose a new directory for the release check. $Destination already exists." }
New-Item -ItemType Directory -Path $Destination | Out-Null
if (!$TestOnly) { $Cli = (Get-Command $Cli -CommandType Application | Select-Object -First 1).Source }

function Invoke-CheckedProgram([string] $Program, [string[]] $Arguments, [string] $Log) {
    & $Program @Arguments *> $Log
    if ($LASTEXITCODE -ne 0 -or (Select-String -Quiet -LiteralPath $Log -Pattern 'Vulkan validation error|D3D12 ERROR|D3D12 CORRUPTION')) {
        Get-Content -LiteralPath $Log -Tail 25 | Out-Host
        throw "Failed to verify $Program. See $Log"
    }
}

$players = @('Woodland', 'Forest')
if ($IncludeScenePlayers) { $players += @('2D', '3D') }
Push-Location -LiteralPath $Checkout
try {
    $rows = foreach ($name in $players) {
        $product = "Engine.$name"
        $directory = if ($name -in '2D', '3D') { 'Engine.Scene' } else { $product }
        $project = "Examples/$directory/$product.nginproj"
        $version = ([xml](Get-Content $project -Raw)).Executable.Version
        $log = Join-Path $Destination $product
        $build = "build/players/$product"
        if (!$TestOnly) {
            $steps = foreach ($step in 'validate', 'cook', 'publish') {
                $flags = @($step, '--project', $project)
                if ($step -ne 'validate') { $flags += @('--configuration', 'Release', '--output', $build) }
                Write-Host "$step $product"
                $time = Measure-Command { Invoke-CheckedProgram $Cli $flags "$log-$step.log" }
                [pscustomobject]@{ step = $step; seconds = $time.TotalSeconds }
            }
            $steps | ConvertTo-Json | Set-Content "$log-commands.json"
        }
        $zip = Get-Item "dist/$product-$version-demo.zip"
        $root = Join-Path $Destination $zip.BaseName
        Expand-Archive -LiteralPath $zip.FullName -DestinationPath $Destination
        $player = Join-Path $root "bin/$product.exe"
        $files = @(Get-ChildItem -LiteralPath $root -File -Recurse)
        $expected = @("bin/$product.exe", 'LICENSE', "share/cps/$product.cps")
        $expected += switch ($name) {
            'Woodland' { 'content.ngap', 'glen.scene.json', 'glen.map', 'trail.run', 'PLAY.md' }
            'Forest' { 'briar.scene.json', 'review.scene.json', 'kingfisher.scene.json', 'PLAY.md' }
            default { 'content.ngap', 'scene.json' }
        }
        $actual = $files | ForEach-Object { [IO.Path]::GetRelativePath($root, $_.FullName).Replace('\', '/') }
        $difference = Compare-Object $expected $actual
        if ($difference) { throw "Unexpected archive layout for $product. $($difference | Out-String)" }
        if (!$TestOnly -and $name -ne 'Forest') {
            $cooked = (Get-FileHash "$build/actions/generated/content.ngap").Hash
            if ($cooked -ne (Get-FileHash "$root/content.ngap").Hash) { throw "Stale pack in $product" }
        }
        # Simulate launching the player from an unrelated directory with no build tools.
        Push-Location $Destination
        $savedPath = $env:PATH
        try {
            $env:PATH = "$env:SystemRoot\System32;$env:SystemRoot"
            if ($name -eq 'Woodland') {
                Invoke-CheckedProgram $player @('--headless', '--replay', "$root/trail.run") "$log-replay.log"
                if (!(Select-String -Quiet -Path "$log-replay.log" -Pattern 'tick=1139 .*embers=10 falls=0 won=1')) {
                    throw 'Mosslight replay did not reach the shrine'
                }
            }
            foreach ($api in 'vulkan', 'd3d12') {
                $verify = if ($name -in '2D', '3D') { '--verify-scene' } else { '--verify' }
                Invoke-CheckedProgram $player @("--$api", $verify) "$log-$api.log"
                Invoke-CheckedProgram $player @("--$api", '--frames', '12') "$log-$api-window.log"
            }
            if ($name -eq 'Forest') {
                Invoke-CheckedProgram $player @('--scene', "$root/review.scene.json", '--camera-route', '--taa', '--frames', '12') "$log-tour.log"
            } else {
                # Isolate a deliberately truncated pack from the extracted player.
                $broken = "$Destination/corrupt-$product"
                New-Item -ItemType Directory -Path "$broken/bin" | Out-Null
                Copy-Item -LiteralPath $player -Destination "$broken/bin"
                if ($name -eq 'Woodland') { Copy-Item "$root/glen.scene.json" $broken }
                else { Copy-Item "$root/scene.json" $broken }
                [IO.File]::WriteAllBytes("$broken/content.ngap", [byte[]](0, 1, 2))
                & "$broken/bin/$product.exe" $verify *> "$log-corrupt.log"
                if ($LASTEXITCODE -ne 1 -or !(Select-String -Quiet -Path "$log-corrupt.log" -Pattern 'pack|truncated|header')) {
                    throw "Damaged pack was not diagnosed by $product"
                }
            }
        } finally {
            $env:PATH = $savedPath
            Pop-Location
        }
        Write-Host "Verified $product"
        [pscustomobject]@{ product = $product; archive = $zip.Name; bytes = $zip.Length; sha256 = (Get-FileHash $zip.FullName).Hash }
    }
    $rows | ConvertTo-Json | Set-Content "$Destination/archives.json"
    Write-Host "Verified players and logs in $Destination"
} finally { Pop-Location }

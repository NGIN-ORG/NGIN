# Run in Windows PowerShell from the checkout. The player runs offscreen.
[CmdletBinding()]
param(
    [string]$Player = 'build/players/Engine.EffectsLab/stage/bin/Engine.EffectsLab.exe',
    [string]$Directory = 'build/m10/performance',
    [ValidateSet('Pairs','Routes','Variants')][string]$Mode = 'Pairs',
    [ValidateRange(2,200000)][int]$Frames = 10000,
    [ValidateRange(1,10)][int]$Pairs = 5
)
$ErrorActionPreference = 'Stop'
$root = (New-Item -ItemType Directory -Force -Path $Directory).FullName
$binary = (Resolve-Path $Player).Path
$hash = (Get-FileHash -LiteralPath $binary).Hash
function Measure-Clip([string]$Name,[string]$Flags) {
    $out = Join-Path $root "$Name.txt"
    $csv = Join-Path $root "$Name.csv"
    $err = Join-Path $root "$Name.err"
    $proc = Start-Process -FilePath $binary -ArgumentList "$Flags --trace `"$csv`"" -PassThru -WindowStyle Hidden -RedirectStandardOutput $out -RedirectStandardError $err
    $peak = 0L
    while (!$proc.WaitForExit(100)) {
        $proc.Refresh()
        $peak = [Math]::Max($peak,$proc.PeakWorkingSet64)
    }
    $proc.WaitForExit()
    if ($proc.ExitCode -ne 0) { throw "$Name failed. See $err" }
    Add-Content -LiteralPath $out -Value "working_set_bytes=$peak sha256=$hash"
    Add-Content -LiteralPath $out -Value $Flags
    Write-Output "$Name $(Get-Content -LiteralPath $out | Where-Object { $_ -like 'frame n=*' })"
}
$size = '--width 2560 --height 1440'
$water = "--scene spillway --tick 1 --pole --tour $size"
switch ($Mode) {
    'Pairs' {
        for ($i=1;$i -le $Pairs;$i++) {
            $order = if ($i % 2) { 'off','on' } else { 'on','off' }
            foreach ($state in $order) {
                $toggle = if ($state -eq 'off') { '--off' } else { '' }
                Measure-Clip "pair-$i-$state" "$water --benchmark $Frames $toggle"
            }
        }
    }
    'Routes' {
        Measure-Clip 'tour' "$water --benchmark 5400"
        Measure-Clip 'soak' '--scene burst --tick 1 --tour --width 960 --height 540 --sparks 4096 --limit 1024 --benchmark 108000'
    }
    'Variants' {
        foreach ($variant in 'sprites','grid','baked','flipbook') {
            Measure-Clip $variant "--scene burst --tick 1 --tour $size --benchmark 960 --volume $variant"
        }
        Measure-Clip 'full' "$water --benchmark 960"
        Measure-Clip 'half' "$water --benchmark 960 --half"
    }
}

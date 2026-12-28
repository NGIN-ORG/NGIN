# M5 Windows demo review

The review build is `06584199a2a1e0c14475c81e3bba9ebc4192a0a6`.
It includes [Briar](../../../Examples/Engine.Forest/PLAY.md),
[Mosslight](../../../Examples/Engine.Woodland/PLAY.md) and two independent
[scene players](../../../Examples/Engine.Scene/README.md). The editor and
qualification tools are separate from the players.

## Reproduce the packages

Start with that revision and its four recorded submodules. Use the
[Windows build prerequisites](../../contributing/building-ngin.md), an
x64 developer prompt with PowerShell 7, Ninja, clang-cl and DXC. From the
repository root run the following. Choose a new destination for each check.

```powershell
$env:CC = $env:CXX = 'clang-cl'
$env:CMAKE_GENERATOR = 'Ninja'
cmake --preset dev
cmake --build build/dev --target ngin_cli
$cli = (Resolve-Path build/dev/Tools/NGIN.CLI/ngin.exe).Path
./Tools/scripts/test-demo-release.ps1 -Cli $cli -Destination build/demo-check -IncludeScenePlayers
```

The [package check](../../../Tools/scripts/test-demo-release.ps1) validates
each manifest, runs the selected generators with `ngin cook`, then calls
`ngin publish`. Its per-player output directories match the authored
Stage inputs. The ZIP files appear under `dist`. Extract each archive in
full and open its executable under `bin`. The loader requires the x64
Visual C++ runtime, D3D12 and the Vulkan loader on Windows, even when only
one API is in use. No compiler, editor, SDK content directory or network
service is needed for play.

All four packages passed file inventory checks, D3D12 and Vulkan verification
and 12-frame window runs from an unrelated directory with just System32 and
Windows on PATH. The test did not disable host networking. The CPU replay
in Mosslight reached tick 1,139 with ten moths, seven jumps, no falls and
the win flag. The three packaged NGAP files matched independent cooks
byte for byte. All three players rejected truncated copies. The separate
`Engine.Replay` CLI test matched 600 ticks and three instances in two worlds.
Its Windows imports contained no graphics runtime. Player imports contained
no shader compiler or editor DLL.

| Product | Cook including host tools, s | Publish including native build, s |
| --- | ---: | ---: |
| Engine.Forest | 23.50 | 16.45 |
| Engine.Woodland | 21.30 | 18.89 |
| Engine.2D | 22.34 | 19.76 |
| Engine.3D | 21.38 | 17.97 |

These are elapsed times on the clean checkout. Other tests ran concurrently.
They include process startup, configuration and build overhead.

## Edit and recover

Use the [native launcher](../../../Tools/NGIN.Editor/README.md) with
`./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Briar`. Ctrl+4 opens Projects.
Select **Project tools** to validate, cook, build, launch or package the
current product. Save edits before launching or packaging. The panel test
used a real Engine.3D snapshot to validate, cook, build and package through
the CLI. A supervised child fixture covers launch and cancellation.

The [session contract](../../guides/ngin-editor-commands.md) describes the
recovery file. After a crash, choose **Open copy** to inspect a separate
document. A subprocess test interrupted the writer without running its
destructors, changed the source independently and verified recovery and
collision handling without replacing the source.

| Native Grove check | Vulkan | D3D12 |
| --- | ---: | ---: |
| Inspector transform commit to successful Present, Release p95 | 6.538 ms | 5.949 ms |
| Same test with API validation | 8.267 ms | 5.941 ms |
| Private bytes at baseline and peak over 100 rendered cycles, API validation | 241,807,360 to 242,860,032 | 227,037,184 to 228,585,472 |
| Reported GPU usage over 100 cycles | 79,536,128 bytes, unchanged | 47,341,568 bytes, unchanged |

The editor verified a change to 128,788 viewport pixels before taking 100
latency samples at 1408 × 832. The timing ends when Present returns. The
lit Briar preview also passed its offscreen check on both APIs.
The [additional D3D12 GPU validation run](../../../Tools/NGIN.Editor/README.md)
exceeded the 32 MiB private-memory growth limit. A static window reproduced
growth with the extra instrumentation. This result is unresolved. Standard
validation and release builds stayed within the limit.

## Inspect art and motion

From the extracted Briar folder run
`./bin/Engine.Forest.exe --taa --camera-route --scene review.scene.json`.
The 60 Hz simulation walks the crossing, turns at the shrine, rises into
flight, cuts at tick 3,240 and returns to the start at tick 5,400. The fixed
run uses 5,401 presentations including tick zero. It is separate from the
continuous flight used for delivery budgets.

The initial D3D12 cut took 563.51 ms. Preparing the destination during load
reduced that interval to 6.53 ms on the same route. First presentation
changed from 936 to 1,323 ms. The prepared view reserves an additional
321,323,976 device bytes when budget permits. A normal interactive session
does not allocate it. Those exploratory timings include concurrent tests.

Use the [diagnostic guide](../../../Examples/Engine.Forest/docs/diagnostics.md)
and [offline viewer](../../../Examples/Engine.Forest/tools/Review.html).
Review the bark, backlight, stand, canopy and vista shots at regular speed
and step through their 24 frames. The original D3D12 holdout failed four
of 30 checks. After ordering visible geometry on the GPU, all 30 comparisons
matched exactly on **each** API at 1280 × 720, with one calibration repeat
and an independent third capture. No tolerance was widened. Inspect the
dark trunk striping, leaf silhouettes against the sky and repeated lines
on the distant slopes before approving any reference.

## Reproduce the qualification runs

The [measurement script](../../../Tools/scripts/measure_forest.py) uses
Python 3.10 or later. Run from the current tools checkout. Use `--checkout`
to point to the clean source tree that produced the extracted player.
Run each workload separately on an otherwise idle GPU. Use a new directory
for every recording. Omit `--player` and `--checkout` to recheck a directory.

```powershell
$player = 'build/demo-check/Engine.Forest-0.1.0-demo/bin/Engine.Forest.exe'
& $player --d3d12 --taa --width 640 --height 360 --soak-seconds 1800 --memory-mib 1024 --soak-log build/soak.csv
python Tools/scripts/measure_forest.py build/soak.csv --soak
python Tools/scripts/measure_forest.py build/run-d3d12 --api d3d12 --player $player --checkout .
python Tools/scripts/measure_forest.py build/run-vulkan --api vulkan --player $player --checkout .
```

The 1440p profile uses native resolution, wind, daytime light, 2048²
shadows, probe lighting, TAA, GPU frustum culling and indexed geometry.
No Hi-Z, dynamic resolution, frame generation or validation is enabled.
The first two runs are separate process starts. The OS and driver caches
are not cleared. Each run drops 30 warm-up frames. Five uncapped traversals
then record 10,000 frames each. The 900 m flight reverses at each end.
One-variable checks use the same path for each pair. The serial comparison
uses the camera tour because the extreme 90 m/s flight can outrun one worker.
Frozen and live updates use a stationary view to keep all terrain resident.

The JSON retains pass counters, driver, command, streaming and memory data.
The CSV records host intervals and the graphics queue span, including page
uploads and waits. The CPU measurement runs from acquisition through update,
extraction, recording and submission, ending before Present. The graphics
span covers the first graphics list through the transition to Present.
The timelines overlap. Each percentile uses nearest rank. The script flags
every interval over 33.3 ms and identifies the largest host component.
That component alone does not establish a root cause.

## Hardware and outstanding checks

Windows 11 Pro build 26300, Balanced power plan, i7-13700KF, 32 GiB RAM,
RTX 4080 driver 32.0.16.1742, virtual disk, clang-cl 22.1.8, DXC 1.9.2602.17,
CMake 3.31.4 and Ninja 1.11.1. The desktop reported 1920 × 1080 at 144 Hz.
The benchmark checks the actual 2560 × 1440 swapchain extent. Physical
1440p at 60 Hz, missed scanouts, input-to-photon latency, HDR presentation,
AMD, Intel and the constrained machine remain unqualified. Windows was
the only platform tested for this review. Artistic approval is pending.

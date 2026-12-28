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

## Results on the RTX 4080

The [machine record](m5-win-4080.json) includes scene and executable
hashes, exact submodule revisions, per-pass timing counts, frame
distributions for all 30 runs, raw trace hashes and the memory samples
summarized below. The packaged executables matched all 30 reference checks
on each API, including the 120 frames across the five review shots.

The following are five consecutive runs of the packaged player on each
API. Each row represents 10,000 measured presentations. All times are in
milliseconds. CPU and graphics columns show p95.

| API | Run | fps | p50 | p95 | p99 | Worst | CPU | Graphics |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| D3D12 | 1 | 227.3 | 4.42 | 5.29 | 5.82 | 9.54 | 5.14 | 5.06 |
| D3D12 | 2 | 231.0 | 4.34 | 5.13 | 5.59 | 8.24 | 5.01 | 4.98 |
| D3D12 | 3 | 231.2 | 4.33 | 5.08 | 5.51 | 10.82 | 4.95 | 4.99 |
| D3D12 | 4 | 213.5 | 4.70 | 5.68 | 6.16 | 9.31 | 5.49 | 5.41 |
| D3D12 | 5 | 223.5 | 4.48 | 5.37 | 5.87 | 8.31 | 5.21 | 5.21 |
| Vulkan | 1 | 239.1 | 4.15 | 4.95 | 5.53 | 41.74 | 1.09 | 4.87 |
| Vulkan | 2 | 239.0 | 4.18 | 5.01 | 5.47 | 7.06 | 1.07 | 4.89 |
| Vulkan | 3 | 242.8 | 4.10 | 4.88 | 5.31 | 7.40 | 1.05 | 4.79 |
| Vulkan | 4 | 239.5 | 4.17 | 5.08 | 5.57 | 12.10 | 1.42 | 4.90 |
| Vulkan | 5 | 242.4 | 4.11 | 5.00 | 5.55 | 7.39 | 1.32 | 4.84 |

D3D12 averaged 225.29 fps with a population standard deviation of 6.55.
Vulkan averaged 240.55 fps with a standard deviation of 1.69. Every run
met the delivery, CPU and graphics percentile limits. The two APIs place
different amounts of host waiting inside acquisition and submission, so
the CPU column cannot by itself establish the relative cost of simulation.
Peak sampled working set was 606.3 MiB on D3D12 and 450.7 MiB on Vulkan.
Peak sampled local usage was 672.5 and 708.0 MiB respectively. No required
inner cells were missing. The longest observed request took ten frames.

### Slow frames requiring review

All six intervals over 33.3 ms in the scheduled series were on Vulkan.
The main thread spent most
of each in polling and acquisition. Graphics spans rose before the waits
appeared on the host. The longest spans in the first burst reached 41.90 ms
at sample 1,887. In the single-worker tour, spans for samples 311 and 312
were 74.77 and 89.50 ms. The two timelines overlap.

| Run | Sample | Delivery ms | Poll and acquire ms | Update and submit ms | Present ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| Steady 1 | 1,888 | 40.00 | 38.67 | 1.11 | 0.22 |
| Steady 1 | 1,889 | 41.74 | 40.77 | 0.76 | 0.21 |
| Steady 1 | 1,890 | 41.09 | 40.24 | 0.64 | 0.21 |
| Steady 1 | 1,891 | 40.55 | 39.73 | 0.59 | 0.23 |
| Serial tour | 313 | 75.57 | 74.47 | 0.72 | 0.39 |
| Serial tour | 314 | 89.06 | 88.44 | 0.44 | 0.19 |

The 156 other samples at those four flight positions across the five
Vulkan traversals took at most 5.86 ms. Neither burst coincided with the
scripted cut. The records show queue delays without missed cells. They do
not identify what interrupted the GPU. The Vulkan check intentionally
returns a review failure, and the original traces are retained.

An additional single-worker replay outside that series did not reproduce
the delay at samples 313 and 314. They took 4.29 and 5.23 ms. A later
burst did recur in the same replay at the following positions. Each
sample had taken under 4 ms in the original single-worker tour. Graphics
time had risen to 46.47 ms at sample 3,457. No inner cell was missing.

| Repeat sample | Delivery ms | Poll and acquire ms | Update and submit ms | Present ms |
| ---: | ---: | ---: | ---: | ---: |
| 3,459 | 46.29 | 45.67 | 0.40 | 0.21 |
| 3,460 | 44.19 | 43.64 | 0.38 | 0.17 |
| 3,461 | 45.12 | 43.96 | 0.84 | 0.32 |
| 3,462 | 43.90 | 43.08 | 0.56 | 0.26 |

### Controls

These are individual measurements, in frames per second. The stationary
comparison measures the cost of checking a fully resident view. It cannot
estimate the cost of loading new terrain during flight.

| Comparison | D3D12 | Vulkan |
| --- | ---: | ---: |
| Indexed, culling enabled | 225.6 | 226.1 |
| Indexed, culling disabled | 183.4 | 183.4 |
| Mesh, culling enabled | 198.7 | 204.5 |
| Camera tour, six workers | 265.7 | 285.5 |
| Camera tour, one worker | 266.4 | 268.2 |
| Stationary, live | 204.5 | 225.4 |
| Stationary, frozen | 213.7 | 225.1 |

The packaged cut took 3.76 ms on D3D12 and 3.79 ms on Vulkan. Cold and
warm first presentations were 1,037 and 933 ms on D3D12 and 813 and
882 ms on Vulkan. Separate vsync-requested runs delivered about 170
presents per second on both paths. This is a host observation. The
monitor's physical refresh and input latency were not independently timed.

### Streaming soak

The original streamer ran for 1,800.35 s at a 1,536 MiB sampled GPU
limit and presented 28,962 frames. With guard coverage prioritized, six
workers and reusable staging, a second run under a 1,024 MiB limit lasted
1,800.17 s and presented 28,979 frames. Both ran at 640 × 360 on D3D12,
reversed 603 times and finished with zero misses and no pending jobs.
These tests overlapped other development work and are excluded from
performance timings.

The second run peaked at 24 pending jobs, 8,095,104 upload bytes per frame,
440.8 MiB of local GPU usage and 618.7 MiB of working set. First and last
minute median working sets were 433.8 and 390.7 MiB. Local usage changed
from 440.0 to 440.8 MiB and remained at 440.8 MiB after draining. The
streaming pools remain resident. The sampled guard checks usage against
the configured cap and 80% of the reported budget. It does not impose a
driver quota or establish a sub-frame high-water mark. Both long soaks
preceded the final draw ordering and camera preload changes.
The final packaged binary repeated the same 1,024 MiB workload for 60 s,
including 959 frames and 19 reversals. It drained without misses or
pending requests. The long runs and the short packaged check have
separate records.

## Verification scope

The native Windows run passed 67 CLI cases (758 assertions), the consumer
workflow, 34 graphics checks, 55 forest and runtime checks, five editor
session checks and 32 editor checks. The forest suite used synchronization
validation for Vulkan and GPU-based validation for D3D12. The editor suite
used standard validation, with the extra instrumentation reported above.
All four Python measurement tests passed. Rechecking the saved series
returns success on D3D12 and a review flag on Vulkan. No queues, hardware
vendors or operating systems beyond the measured configurations are
certified by these tests.

## Hardware and outstanding checks

Windows 11 Pro build 26300, Balanced power plan, i7-13700KF, 32 GiB RAM,
RTX 4080 driver 32.0.16.1742, virtual disk, clang-cl 22.1.8, DXC 1.9.2602.17,
CMake 3.31.4 and Ninja 1.11.1. The desktop reported 1920 × 1080 at 144 Hz.
The benchmark checks the actual 2560 × 1440 swapchain extent. Physical
1440p at 60 Hz, missed scanouts, input-to-photon latency, HDR presentation,
AMD, Intel and the constrained machine remain unqualified. Windows was
the only platform tested for this review. Artistic approval is pending.

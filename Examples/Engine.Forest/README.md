# Briar

Collect five amber crystals along a woodland trail. Turn off gravity-driven
projectiles or fireflies while you play, then switch to an editable block
world and try the same trail again. Both worlds use the same input, simulation
plugins, camera, shaders and GPU visibility pass.

![The Bell Crossing in the lit forest, rendered on Vulkan.](docs/bell-gate.jpg)

The [M5 Windows review](../../docs/plans/measurements/m5-review.md)
includes packaging, the 90-second tour, frame comparison and the
steady flight benchmark.

For the [M4.6 measurements and review route](../../docs/plans/measurements/m46-review.md),
start at **3** for the river, **4** for copper-coloured woods or **7** for
the view above the canopy. **R** returns to the trail. Watch for
[butterflies](docs/wildlife.md) near flower patches. **M** toggles the
[spatial ambience](docs/ambience.md). Pass `--mute` for a silent start.

## Play

Run `./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Briar -Api d3d12` from the
repository root and press **F5**. The project supplies gameplay, terrain
generation and landmark placement to the [Woodland renderer](../../Packages/NGIN.Renderer.Woodland/README.md).
**F7** pauses, **F6** steps and **F5** stops. Voxel edits last for one session.

For image review, run `Engine.Forest --d3d12 --width 1280 --height 720
--diagnostics captures` with a new directory. Open the local
[frame viewer](tools/Review.html) and select the captures folder.
The [review guide](docs/diagnostics.md) covers the five shots, motion,
depth, linear light and scene object IDs.

For comparison runs add `--trace --gpu-timings --record run.json` to
`--benchmark N`. The CSV includes a graphics queue span in nanoseconds,
from the first submitted list (including page upload) through the Present
transition. It includes gaps and queue waits. The JSON reports its p95,
time from player entry to first successful present, and memory sampled on
the first, last and every 120th frame. Use `--paced` for a separate vsync
run. The uncapped benchmark remains the default.

Compare an indexed `--expedition` run with `--no-cull`, `--mesh` or
`--serial-stream` (one cell worker) individually. Use `--stationary` alone
and then with `--freeze-stream` for the same view with animation and fixed
resident pages. Freezing requires a fully loaded stationary scene.

For the streaming stress test, run `Engine.Forest --d3d12 --taa --width 640
--height 360 --soak-seconds 1800 --memory-mib 1536 --soak-log soak.csv`.
Keep the window visible. This separate, paced workload turns every 48 frames,
holds the last position to settle workers, and drains submitted GPU work.
The CSV samples the device budget and Windows working set once per second
and after draining. The run fails on missing budget data, a sampled usage
above the smaller of the requested cap and 80% of budget, a Windows working
set over 6 GiB, missed inner cells or unfinished streaming. This is a sampled
limit, not a driver allocation quota. Working set is unavailable (0) on
other hosts.

Run from the repository root with the [NGIN CLI](../../docs/getting-started/installation.md)
on PATH. Use a C++23 toolchain, the Vulkan SDK and a DXC with SPIR-V support.
The Linux project also uses the `spirv-cross` host tool, OpenGL/GLX, Xlib
and XCB development files, and an X11 or XWayland display for play.
For Ubuntu with DXC and Vulkan already set up, install `spirv-cross`,
`libgl-dev`, `libglx-dev`, `libx11-dev` and `libxcb1-dev`.
Windows also needs a recent Windows SDK and DXIL validation support. See
[Hello.Graphics](../Hello.Graphics/README.md) for provider requirements.

```sh
ngin validate --project Examples/Engine.Forest/Engine.Forest.nginproj
ngin build --project Examples/Engine.Forest/Engine.Forest.nginproj --configuration Release --output build/manual/Engine.Forest
ngin run --project Examples/Engine.Forest/Engine.Forest.nginproj --configuration Release --output build/manual/Engine.Forest
```

Append `--` and application flags to the run command. Windows defaults to
D3D12 and accepts `--vulkan`. Linux prefers Vulkan and accepts `--opengl`.
Use `ngin publish` with the same project, configuration and output arguments
to create `dist/Engine.Forest-0.1.0-demo.zip`. See [PLAY.md](PLAY.md) for
the packaged controls and [90-second route](content/review.scene.json).

On a forest route, adjacent ticks separated by at least 32 metres on X
or Z mark a hard cut. Playback holds the outgoing shot between those ticks.
If the memory budget permits, the first destination is populated at load
time. On the review route this adds 321,323,976 bytes on the device until
the next scene load. The player reports the allocation and counts prepared
and cold transitions separately. Ordinary play allocates no second view.


To test software Vulkan such as llvmpipe when no hardware Vulkan adapter
is available, use `-- --vulkan --allow-software --width 800 --height 450 --shadow-size 1024`.
Add `--still-air` to stop vegetation movement. This allows the renderer to
reuse sun depth inside each stabilized region. Press G to restore wind. Try `--voxel`,
`--dusk` or `--no-hud` for alternative starting views.

### Light probes

The forest bakes sky visibility and diffuse bounce on scene load
and streams additional lighting with the terrain. Try
`--camera-route` and compare against `--camera-route --no-probes` at the
same light setting. At the gate the path under the canopy picks up green
from the foliage and warm reflections from nearby bark. Voxel editing
defaults to the faster sky approximation. Use `--probes` to include the
bake on every voxel rebuild.

The [baker](../../Packages/NGIN.Renderer.Woodland/src/Probes.cpp) accumulates linearized tints and fractional
area coverage in one-metre cells. Leaves block less than bark. The central
64 × 64 m route has 9,216 probes. Each integrates 48 rays, recording upward
sky visibility and a distance-weighted diffuse reflection estimate.
Wilderness workers bake 16 rays per probe into an 8 × 8 × 8 volume for
each 16 m cell of the canopy ring. A page tag identifies the world cell
and the vertical origin of its probes. Geometry and lighting publish in
the same upload and count against the same per-frame transfer limit.

The [vertex lookup](../../Packages/NGIN.Renderer.Woodland/shaders/Probes.hlsli) interpolates eight neighbors on
a two-metre lattice at rest-pose coordinates, including across page edges.
Unpublished cells and mismatched tags fall back to sky lighting. The
route and 169 lighting pages occupy 1,534,608 bytes in total. The run
record's `probeBakeNs` covers the static initialization. Individual worker
bakes run during cell generation. Direct sun, lamp lighting and shadows
remain separate. Thin walls can leak light, and a cell's bake only sees
its own geometry. Wind and moving objects do not rebuild this field.
For the broader technique, see NVIDIA's
[research on irradiance fields](https://research.nvidia.com/publication/2019-05_dynamic-diffuse-global-illumination-ray-traced-irradiance-fields).

The [earlier measurements](docs/probe-benchmarks.json) predate streamed
lighting and the larger central volume. They used one 600-frame
1440p indexed trail run per configuration and one separate timestamp run
on the Windows RTX 4080 setup below. The switch was opt-in when recorded.
Use `--no-probes` to reproduce runs with `probeBytes` equal to zero.
With probes enabled the field occupied 90,000 bytes. The CPU bake took
57.3 ms on Vulkan and 57.2 ms on D3D12 before warmup. Host delivery was
498.0 and 504.3 presents/s on Vulkan without and with probes, and 471.5
and 477.1 on D3D12. Timing varied across runs. Earlier geometry, temporal
and occlusion measurements below all predate the probe field.

### HDR display experiment

`--hdr` requests a Windows linear scRGB swapchain. The player reports
when the display or provider rejects the request and retries SDR in
that case. No display settings are changed. Benchmark records distinguish
the requested command from the active `scRgb` output. Linear HUD white
is fixed at 200 nits and highlights roll toward 640 nits. These are demo
settings, independent of the desktop SDR slider and display peak.
See [Microsoft's scRGB encoding guidance](https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range).

`--hdr --verify` exercises the FP16 display shader and reads back the
actual frame without a display. It checks channel bounds, alpha and
highlights beyond 200 nits. PPM exports always use SDR and reject `--hdr`.
Windows validation on the test desktop exercised SDR fallback. Checking
color and brightness on a physical HDR display remains open.

### Check the renderer in WSL

With WSLg and `/dev/dxg`, start the player normally. Briar first checks
for hardware Vulkan. If that fails it tries [OpenGL 4.6](../../Packages/NGIN.Graphics.Backend.OpenGL/README.md)
through Mesa D3D12. Startup prints the selected API, adapter and driver.
For example, `OpenGL | D3D12 (NVIDIA GeForce RTX 4080)` means the Windows
GPU is rendering. Software Vulkan is a last resort that requires
`--allow-software` and prints a CPU warning. Explicit API flags bypass
automatic fallback.

```sh
./build/forest/Engine.Forest
./build/forest/Engine.Forest --opengl --validation --verify
```

Briar sets `GALLIUM_DRIVER=d3d12` inside the WSL process when no explicit
driver or software override is present. To pick an adapter on a multi-GPU
machine, try `MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA ./build/forest/Engine.Forest --opengl`.
GLX requires a working `DISPLAY` even for captures. On a headless host,
use `--vulkan`. Run `vulkaninfo --summary` to check Vulkan devices separately.

### Windows build

On Windows, use an x64 Visual Studio developer shell with clang-cl, Ninja,
a Vulkan SDK with SPIR-V DXC and Windows SDK DXC with DXIL validation.
Build on a machine authorized to run local developer executables. The shader
compiler runs during the build.

The [Windows baseline](../../docs/plans/measurements/briar-win-4080.md)
records the tested RTX 4080 configuration, validation setup and results.

```powershell
cmake -S Examples/Engine.Forest -B build/briar-win -G Ninja -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=Release
cmake --build build/briar-win --target Engine.Forest
.\build\briar-win\Engine.Forest.exe --d3d12
```

### Compare frame delivery

Pass `--benchmark 600` to walk toward each crystal at a fixed simulation
step of 1/60 s per presented frame. The route restarts after the last crystal.
The player requests VSync off, ignores gameplay input and discards 30 warmup
frames before collecting the requested number of intervals between successful
present calls. The desktop compositor may still pace presentation. Closing
the window, resizing it or pressing Escape interrupts the run. The benchmark
also rejects a drawable smaller or larger than the requested size. Use the same
viewport, shadow size, starting world, wind, light and HUD on each machine.

```sh
./build/forest/Engine.Forest --benchmark 600 --width 1280 --height 720 --shadow-size 2048 --record trail.json
```

The report includes average FPS, nearest-rank p50, p95, p99 and worst
interval in milliseconds. These are host observations including any time
blocked by presentation. GPU timestamps and input latency require separate
measurements. Keep validation disabled for timing runs. Use `--record FILE`
with `--benchmark` to write the completed run to JSON, including adapter,
driver, compiler, arguments, settings, timing method and interval statistics.
Supply an absolute path when running through the staged launcher. The
configuration field is null when no build configuration label was provided.

The `capabilities` object records the provider's limits, native mesh and
task shader inventory, graphics timestamp properties and a local memory
snapshot after draining the last frame. Unknown values are null. A native
feature can be available even when no portable pipeline uses it.

For frame pacing diagnostics add `--trace` to `--benchmark 10000 --record trail.json`.
This writes `trail.json.csv` after measurement. Each row partitions a host
interval into time through event polling and acquisition (including retries
and previous-frame bookkeeping), update through submission (including frame
slot waits), and the present call through the end timestamp. The three
durations are in nanoseconds. Their sum recovers the original interval.
The trace adds two clock reads per frame and reserves 24 bytes per sample.
Use untraced runs for the primary comparison.

On timestamp-capable devices add `--gpu-timings` to a recorded benchmark.
It enables native timestamp queries after warmup and drains completed
pass samples periodically. The JSON `gpuTimings` array groups durations
by pass and physical queue, recording count, mean and peak in microseconds.
Uploads of wilderness pages are intermittent. Queue overlap and host
presentation mean that summing the rows cannot recover frame time. Profile
separately from the primary uninstrumented run.

### Compare indexed draws and mesh dispatch

```sh
./build/forest/Engine.Forest --indexed --verify
./build/forest/Engine.Forest --mesh --validation --verify
./build/forest/Engine.Forest --mesh --benchmark 600 --record mesh.json --gpu-timings
```

The default `--indexed` profile builds counted indexed indirect draws.
`--mesh` requests native mesh shading for the opaque color pass. The
player reports the selected path and writes it to the `geometry` field.
It falls back to indexed when support, output size or dispatch capacity
is insufficient. Both profiles use the same GPU culling, deformation,
materials, shadow caster bins and streamed pages.

The [mesh culler](../../Packages/NGIN.Renderer.Woodland/shaders/Cull.cs.hlsl) partitions each surviving group
into contiguous packets of up to 32 triangles. A 32-thread [mesh shader](../../Packages/NGIN.Renderer.Woodland/shaders/Forest.ms.hlsl)
outputs up to 96 corners, preserving hard edges and vertex-specific root
weights. This first experiment uses packed triangle corners with local
indices. It does not deduplicate vertices or generate normal cones. The
host bounds all reservations against the entire static geometry and both
page capacities. Dispatch uses the GPU's X group count as the command count
with a one-command cap. Both [Vulkan](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDrawMeshTasksIndirectCountEXT.html)
and [D3D12](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-executeindirect)
define the executed count as the smaller value. The indexed unculled
draw remains the image reference in verification mode.

#### Bell Crossing measurements

The [individual records](docs/briar-benchmarks.json) cover Windows,
clang-cl 22.1.8 Release and an RTX 4080 running NVIDIA 617.42. All runs
used a 2560 × 1440 window, two 2048² shadow maps, day, wind, 30 warmup
frames and 600 measured intervals. Validation and CPU tracing were off.
The trail used the HUD. The first four numeric columns give independent
medians from three runs per profile. The last column is the mean duration
of the Grove color pass in a separate timestamped run.

| API | Geometry | Presents/s | p50 ms | p95 ms | p99 ms | Grove µs |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Vulkan | Indexed | 521.9 | 1.868 | 2.632 | 2.938 | 1,136.5 |
| Vulkan | Mesh | 509.3 | 1.919 | 2.565 | 2.803 | 971.3 |
| D3D12 | Indexed | 486.3 | 2.014 | 2.755 | 3.088 | 1,142.2 |
| D3D12 | Mesh | 465.2 | 2.071 | 2.800 | 3.036 | 946.0 |

Mesh shading reduced measured color-pass time here. Overall delivery
varied between runs and showed no consistent advantage. Indexed remains
the default. In the indexed timestamp runs both shadow passes together
averaged 283 µs on Vulkan and 288 µs on D3D12. Shadow rendering includes
offscreen casters. The visibility pass averaged 3.5 and 4.5 µs respectively.

The first sweep exposed a cold restart at the last crystal. The median
worst interval across three indexed runs fell from 33.26 to 3.18 ms on
Vulkan and 40.50 to 3.45 ms on D3D12 after retaining the route's outer
ring. The `beforeAnchor` records preserve the original observations.
Both APIs reported zero differing pixels between native mesh shading
and full indexed geometry in a 960 × 540 validation run covering the
opening view and the voxel world, using the threshold below.

#### Current-frame occlusion

`--hiz` adds a depth-only draw of static opaque core geometry before
visibility. It excludes the brook and moving foliage. Each in-flight slot
owns a [reversed-depth pyramid](../../Packages/NGIN.Renderer.Visibility).
The [forest shader](../../Packages/NGIN.Renderer.Woodland/shaders/Occlusion.hlsli) projects motion-expanded bounds
in camera space, skips near-plane intersections and partly offscreen boxes,
then tests a conservative pixel rectangle against up to four minima.
It implements the projection and query locally because the CLI requires
project-local shader includes. The shared package builds every level.
The [AMD presentation on hierarchical depth](https://gpuopen.com/download/gdc-2019-agtd4-high-zombie-throughput-in-modern-graphics.pdf#page=60)
describes the occluder-first approach. Neither shadow list uses camera
occlusion. No previous-frame depth or CPU visibility feedback is involved.

With `--mesh --hiz --verify --width 960 --height 540`, Vulkan and D3D12
each rejected 105 forest and 152 voxel clusters, with zero differing
pixels against the unculled indexed reference. Test at odd resolutions
too. `--width 513 --height 289` exercises both horizontal and vertical
edge footprints. Captures print submitted packets and rejected groups.
The window title and JSON `pyramidBytes` report persistent pyramid memory.

The [matched Hi-Z runs](docs/hiz-benchmarks.json) used the same RTX 4080
and 1440p indexed trail settings, one uninstrumented comparison and one
separate timestamp capture per path. The three persistent pyramids used
14,746,272 bytes combined, plus a transient 14,745,600-byte D32 seed per
frame. Vulkan averaged 531.2 presents/s with frustum tests alone and
471.8 with Hi-Z. D3D12 averaged 494.9 and 393.4 respectively. In the
timestamp captures, static depth and pyramid construction cost 56 and
42 µs on Vulkan, 64 and 51 µs on D3D12. Host delivery regressed on both
APIs, so this remains an explicit experiment. The measured version used
an early exit in the four-sample test. The final shader gathers all four
samples to avoid an uninitialized temporary in Mesa's GLSL translation.

#### Temporal antialiasing

`--taa` requests native-resolution temporal filtering. Try moving through
the bridge on the authored camera route. To compare a particular view,
remove `--taa` from the last command and use another output name.

```sh
./build/forest/Engine.Forest --camera-route --taa
./build/forest/Engine.Forest --mesh --hiz --taa --verify --validation
./build/forest/Engine.Forest --camera-route --trail-step 345 --taa --capture bridge.ppm
```

The [temporal variant](../../Packages/NGIN.Renderer.Woodland/shaders/Motion.ps.hlsl) writes radiance and motion
in the same draw. It projects both poses of the [animated vertex](../../Packages/NGIN.Renderer.Woodland/shaders/Canopy.hlsli)
and applies one coverage test to both outputs. An eight-phase
subpixel jitter moves the sample position. [Reprojection](../../Packages/NGIN.Renderer.Woodland/shaders/Temporal.ps.hlsl)
rejects invalid coordinates and inconsistent prior depth. It clips history
to the new 3 × 3 neighborhood and reduces reuse for high contrast and large
motion. See Brian Karis's [temporal supersampling presentation](https://www.advances.realtimerendering.com/s2014/index.html).
The HUD draws after the resolve. The sky has no history. Emissive particles
and water glints lack their own motion and can leave short trails.

Single-frame captures pre-roll up to eight preceding camera ticks or
accumulate a fixed gameplay snapshot. Resize, scene replacement, camera
cuts and time discontinuities reset history. The tests compare the same
subpixel phase after a full cycle and check a camera cut and explicit reset
against cold frames. In a 960 × 540 mesh and Hi-Z verification, Vulkan and
D3D12 each had zero differing pixels on both reset comparisons.

Two paired RGBA16F allocations store radiance, motion and linear depths.
`temporalBytes` reports 112.5 MiB at 1440p or 253.125 MiB at 4K.
The earlier M4 [matched sample](docs/temporal-benchmarks.json) used the same RTX 4080
indexed trail settings as above. Each row gives two uninstrumented 600-frame
runs, then mean costs from a separate timestamped TAA run.

| API | Size | Spatial presents/s | TAA presents/s | TAA p95 ms | Motion µs | Resolve µs |
| --- | --- | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 2560 × 1440 | 493.5 | 400.8 | 3.324 | 256.5 | 126.9 |
| D3D12 | 2560 × 1440 | 458.6 | 398.1 | 3.544 | 291.3 | 127.4 |
| Vulkan | 3840 × 2160 | 283.5 | 226.2 | 5.310 | 430.1 | 296.9 |
| D3D12 | 3840 × 2160 | 278.9 | 230.5 | 5.379 | 431.8 | 297.9 |

That sample predates the combined pass. Spatial filtering remains the
default given the bandwidth and memory cost of temporal history.

### Explore the wider forest

Leave the marked trail on foot or fly with F. The 1,024 m square map has
a central 64 m square containing the hand-composed route. A deterministic
generator covers the other 4,080 cells. Press **3** to walk by the stream
at Kingfisher Bend, **4** to explore Copper Hollow, **5** for Fern Ridge,
**6** for Birchwood and **7** to fly over the canopy. Press **R** to
restart on the main trail. Use `--lookout 3` through `--lookout 7` at
launch or in a capture. The additional eight-second river camera crosses
the 192 m cell boundary just above the water.

![Kingfisher Bend with reflected trees and ripples on the water](docs/bend-46.jpg)

```sh
./build/forest/ForestStreamTests --survey
./build/forest/ForestStreamTests --dense
./build/forest/Engine.Forest --expedition --benchmark 600 --record expedition.json
./build/forest/Engine.Forest --expedition --capture canopy.ppm --trail-step 195
./build/forest/Engine.Forest --scene Examples/Engine.Forest/content/kingfisher.scene.json --camera-route --taa
```

The CPU survey builds every wilderness cell at three levels of detail.
It checks page capacities for distant, permanent and additional geometry.
On the Windows Release build the survey generated 53,040 canopy trees,
5,493,226 grass and fern clumps and 145,528,278 detailed triangles.
The count excludes the central route, saplings and flowers from the
population totals. The triangles include all wilderness geometry.
Population depends on climate, slope, soil
and proximity to trees. These are whole-map counts. The GPU sees a small
moving subset. `--expedition` flies a 900 m transect at a simulated 90 m/s
above the canopy, reversing after 600 frames. It disables the HUD, amber
and trail particles, so it has its own benchmark name in JSON.

The [streamer](../../Packages/NGIN.Renderer.Woodland/src/Stream.cpp) uses three rolling grids with a guard ring.
Each terrain cell is 16 m square. The 25 × 25 grid carries the horizon
on a two-metre lattice. It reuses the same tree placement, heights,
pigments and lean as the 13 × 13 canopy grid. The canopy grid preserves
the half-metre collision lattice, trunks, roots, main branches and
lighting probes. Both representations overlap from 53 to 84 m. A 7 × 7
inner grid adds flowers, dogwood colonies, grass ribbons, ferns, seed
heads and secondary branches. Each plant contracts to its own root
starting between 23 and 28 m and finishing between 37 and 41 m.
The [same deformation](../../Packages/NGIN.Renderer.Woodland/shaders/Inputs.hlsli)
applies to motion, color and both shadow passes. A cold crossing test
renders independent populations 0.2 mm apart across a cell boundary.
Six Base workers share at most 24 outstanding jobs. Each frame publishes
up to 12 pages (8,100,000 bytes including probe transfers) on the graphics
queue. Three reusable staging buffers reserve 24,300,000 bytes. A buffer
can be reused when its frame slot completes. Terrain and canopy coverage
are scheduled before extra near detail. The record includes the longest
request-to-publication delay in frames and peak queued jobs. Startup and
cuts across multiple cells fill the new view synchronously.
The trail keeps a fixed outer ring so restarting does not trigger a cold load.
The [geometry clipmap technique](https://developer.nvidia.com/gpugems/gpugems2/part-i-geometric-complexity/chapter-2-terrain-rendering-using-gpu-based-geometry)
informed the rolling cache. Run `--dense` on ForestStreamTests for an
exhaustive page budget check with maximum planting and brush density.

The `wilderness` object records the fixed vertex and index allocation
(350,288,400 bytes), peak ordinary update bytes, total stream uploads,
stale jobs and any missing inner cells. It also reports the final active
tree and clump counts and triangle candidates *before* camera culling.
It excludes the static trail and temporary staging. A benchmark fails
on a missing cell inside the guard ring. Normal playback has no visibility
readback. Captures print counts of camera-frustum draws, including whole
wilderness cells. A draw can still be fully occluded. Active cells and
trees count the canopy grid once. Triangle candidates also include
the overlapping horizon and understory.

In the earlier M4 expedition runs, one per geometry path and API,
the final active set held 1,573 trees and 12,517 ground-cover clumps.
There were no missing inner cells. Peak ordinary update size stayed below
3.25 MB. Each run uploaded roughly 492 MB over the whole flight, including
startup. The final set contained 440,581 wilderness triangle candidates.
The authored route contributed a separate 271,416 triangles in 4,241
core clusters. These counts predate the change to additive detail.
The current frame's cull rejects distant geometry beyond
the 176 m reversed-depth horizon.

### Earlier woodland baseline

The grove grew from 179,861 to 251,771 triangles. The table compares the
previous grove and the new one on the same RTX 4080, NVIDIA 617.42 and
Windows clang-cl 22.1.8 Release build setup. Each column gives the median
of three runs of the fixed route at 2560 × 1440 with 30 warmup frames and
600 measured intervals per run. Both versions ran with daylight, wind,
HUD and 2048² shadows. Validation and tracing were off.

| API | Grove | Presents/s | p50 ms | p95 ms |
| --- | --- | ---: | ---: | ---: |
| Vulkan | Previous | 881.9 | 1.093 | 1.686 |
| Vulkan | Updated | 804.8 | 1.171 | 1.885 |
| D3D12 | Previous | 744.7 | 1.112 | 2.908 |
| D3D12 | Updated | 641.1 | 1.184 | 3.434 |

The [12 individual runs](../../docs/plans/measurements/briar-woodland-win-4080.json)
are short host measurements. Presentation varied across runs,
especially on D3D12, which ranged from 568 to 655 presents/s on the
updated grove. GPU time for individual effects remains unmeasured.

## Controls

| Control | Action |
| --- | --- |
| WASD, Shift, Space | Move, run, jump |
| Left drag or arrows, wheel | Look around and zoom |
| F, then Q or E | Toggle flight, descend or climb |
| Enter or right click | Throw a ball. Watch for sparks when it hits the ground. |
| 1 and 2 | Toggle the physics and particle plugins independently. Stopping a plugin clears its objects. |
| V | Switch worlds and restart the trail |
| B and X | In voxel mode, aim at a block within nine metres and place or remove one. Delete also removes. |
| Z and Y | Undo and redo voxel edits. The last 512 edits stay in memory across world switches until exit. |
| N, C and G | Change the light, toggle shadows and toggle wind |
| Tab and H | Show controls and hide or restore the HUD |
| F3 | Cycle through FPS and milliseconds, the frame-time graph and no counter |
| P, R and Escape | Pause simulation, restart the trail and exit |

Walk near each crystal in sequence. A gold arrow at the edge points back
toward an offscreen crystal. Restarting keeps voxel edits. Flight and movement
follow terrain height. Trees, rocks, vertical walls and overhangs have no
solid collision geometry in this demo.

## Edit the bell crossing

![The Bellwater footbridge on Vulkan, with a lantern above the brook and bronze chimes visible through the trees.](docs/bellwater.jpg)

The [route scene](content/briar.scene.json) places a moss gate, its two
lanterns, a footbridge and lamp, the brook and an amber shrine. The player
loads `briar.scene.json` beside its executable by default. Pass
`--scene Examples/Engine.Forest/content/briar.scene.json` to play edits from
source directly. The voxel world stays separate.

For the [native editor](../../Tools/NGIN.Editor/README.md), build an optional
preview pack. From the repository root, after configuring the Windows builds
shown in the guides, run

```powershell
cmake --build build/briar-win --target ForestRoutePack
.\build\editor-win\NGIN.Editor.exe --scene Examples/Engine.Forest/content/briar.scene.json --pack build/briar-win/briar.ngap
.\build\briar-win\Engine.Forest.exe --scene Examples/Engine.Forest/content/briar.scene.json
```

The preview tool emits v1 source meshes under the build directory, then
uses the existing asset cooker. It shares the player's landmark geometry,
with an RGB555 palette for the editor. Its 32 m terrain cutout omits grass
and wildflowers. The player generates full detail, animation and lighting
from the same mesh IDs and ECS world poses. Editing transforms requires no
recook. Keep the terrain reference at the origin. Its shape and the river
channel are procedural. The bridge deck supplies a walkable surface for
the camera, particles and projectiles. Lanterns follow parent transforms
and this scene supports up to 32 visible lantern lights. All meshes and colors are
original to this repository.

Landmark `tint` uses four linear RGBA multipliers. Each lantern's RGB
affects its light as well as the visible glass. A child's tint is
independent of its parent's. The player uses an opaque cutout for the
gate, lanterns, bridge, shrine and brook. An opacity below 0.5 removes
the landmark from geometry, shadow casting, probe baking and lighting.
At 0.5 or higher the surface is opaque. This keeps the depth-only shadow
and occlusion passes consistent with the color pass. The editor preview
can show intermediate coverage. Tint leaves bridge collision unchanged
and does not recolor the procedural landscape through its terrain reference.

### Play a camera track

The scene's `landscape` member stores wind, terrain and biome strokes,
planted trees and camera keys. Its ten authored keys run from the birch at the trailhead
through the lantern gate and across the bridge, ending beneath the
chimes after 10.5 seconds. Use `--camera-route` to play it without pickups,
particles or HUD. Press R to restart. The camera holds on the final key.
Specify `--scene` to use your saved changes.

```sh
./build/forest/Engine.Forest --camera-route
./build/forest/Engine.Forest --camera-route --trail-step 345 --capture bridge.ppm
./build/forest/Engine.Forest --camera-route --frames 211 --sequence bell-crossing --width 800 --height 450
```

Track time uses 60 ticks per second. Positions are metres. Positive yaw
turns from −Z toward +X. Positive pitch looks up. Field of view is the
full vertical angle in radians. A camera benchmark advances one tick
per present. `--sequence` writes PPM files at three-tick intervals
(20 fps) into a new or empty directory. A single capture samples
`--trail-step` directly.

Sculpting changes the shared terrain lattice and collision height.
Exclusion strokes suppress procedural trees and ground cover while
retaining authored landmarks. Lower cover thins the undergrowth.
Higher cover fills out grass clusters. Biome paint blends spruce, birch,
meadow and autumn habitats. Hand-placed trees survive a procedural
exclusion. The streamer uses an immutable
copy of the same strokes, filtering to each tile plus a halo for roots.
The voxel field is independent. A saved wind multiplier in [0, 2]
controls vegetation motion in the player. G toggles it on and off.

## What runs

- [NGIN.Platform](../../Packages/NGIN.Platform/README.md) samples native
  keyboard and pointer events. [Game](src/Game.cpp) also consumes synthetic
  input for the headless traversal test.
- [NGIN.Engine](../../Packages/NGIN.Engine/README.md) advances the optional
  physics and particle plugins at 120 Hz. The application owns the variable
  rate camera and gameplay. Plugins are statically registered. A game can
  supply its own plugin and terrain callback without linking a renderer.
- [Grove](src/Grove.cpp) generates the terrain, trees, ground cover, rocks
  and block field. Walk under the maple to see folded leaf sprays, drooping
  spruce branches, daisies and spotted mushrooms. Voxel editing uses grid
  ray traversal and exposes only faces next to air. Each successful edit
  rebuilds the whole mesh and waits for prior frames. Large or continually
  changing worlds need chunk updates.
- [Mesh](src/Mesh.hpp) spatially sorts triangles and builds conservative
  bounds for groups of up to 64 triangles. [Compute](../../Packages/NGIN.Renderer.Woodland/shaders/Cull.cs.hlsl)
  rejects groups outside the camera frustum. An [ordered scan](../../Packages/NGIN.Renderer.Woodland/shaders/Compact.cs.hlsl)
  packs the visible commands in input order for indexed and mesh paths.
  This keeps equal-depth fragments consistent across runs. See the
  [GPU Gems chapter on parallel prefix sums](https://developer.nvidia.com/gpugems/gpugems3/part-vi-gpu-computing/chapter-39-parallel-prefix-sum-scan-cuda).
  The [renderer](../../Packages/NGIN.Renderer.Woodland/src/Renderer.cpp) compacts two additional caster
  lists independently of camera visibility so an offscreen tree can
  shade the trail. The 18 m and 88 m square light-space regions move
  in whole texel increments. Filtered shadow comparisons blend through
  their overlap. Both depth maps use `--shadow-size` on each side.
  The pair takes 32 MiB at 2048². See Microsoft's guidance on
  [cascade transitions](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/cascaded-shadow-maps)
  and [stabilizing the projection](https://learn.microsoft.com/en-us/windows/desktop/DxTechArts/common-techniques-to-improve-shadow-depth-maps).
- [Wind](../../Packages/NGIN.Renderer.Woodland/shaders/Inputs.hlsli) uses one byte of each vertex tint for a
  root-to-tip weight. A moving gust reaches the canopy before the grass.
  Walk into the undergrowth or throw a ball to bend nearby plants. The
  first active projectile contributes, and the same deformation applies
  to the shadow and color passes. For background on painting stiffness into vertex colors,
  see [Tiago Sousa's vegetation chapter in GPU Gems 3](https://developer.nvidia.com/gpugems/gpugems3/part-iii-rendering/chapter-16-vegetation-procedural-animation-and-shading-crysis).
- Two generated, mipmapped tiles carry [broadleaf and pine cutouts](../../Packages/NGIN.Renderer.Woodland/include/NGIN/Renderer/Woodland/Foliage.hpp)
  and [bark, mineral relief and fallen leaves](../../Packages/NGIN.Renderer.Woodland/include/NGIN/Renderer/Woodland/SurfaceTile.hpp). The
  mask filter adjusts the threshold distribution at each level to retain
  coverage. See [Computing Alpha Mipmaps](https://the-witness.net/news/2010/09/computing-alpha-mipmaps/).
- [Water reflections](../../Packages/NGIN.Renderer.Woodland/shaders/Water.ps.hlsl) trace up to 22 samples against
  the current depth image and refine visible hits before temporal filtering.
  At screen edges, disocclusions and beyond 55 m, water uses the approximate
  sky and treeline. The riverbed and foam are procedural. Mountain
  silhouettes belong to the sky outside the playable terrain.
- [Clustered lighting](../../Packages/NGIN.Renderer.Woodland/shaders/Lights.cs.hlsl) assigns lanterns to 32 × 18
  screen tiles and 16 logarithmic depth slices. The first row of the
  32 × 289 RGBA32F grid stores the 32 lights. Each remaining texel stores
  a mask in four byte lanes. Both geometry paths read the same grid.
  The player rejects a 33rd visible lantern during scene load.
- [Material shading](../../Packages/NGIN.Renderer.Woodland/shaders/Forest.ps.hlsl) uses filtered detail normals,
  a GGX sun reflection with correlated Smith visibility, and a diffuse
  lobe weighted by the remaining light. See [Filament's shading equations](https://google.github.io/filament/Filament.md.html).
  Foliage receives an artistic transmission term. Indirect light uses
  sky and local probe lighting. The lanterns and active amber crystal
  are local emitters without individual shadows. A quarter-resolution
  separable filter spreads highlights. The [display pass](../../Packages/NGIN.Renderer.Woodland/shaders/Display.ps.hlsl)
  applies depth-based contact shading, sun shaft filtering, spatial edge
  smoothing, bloom and tone mapping before the HUD. The `--taa` variant
  sharpens local detail and reduces spatial smoothing after reprojection.
  Streamed textures and physical GPU qualification are still in
  the [engine plan in the documentation index](../../docs/README.md#work-on-ngin-itself).

## Verify

The native test harness builds the same player and the CPU fixtures. Remove
the software flag to require hardware. Add `-DNGIN_FOREST_WINDOW=ON` and
`-DNGIN_PLATFORM_WINDOW_TESTS=ON` for desktop checks. Validation requires the
corresponding native validation layers. The CMake harness detects the GL
dependencies. Pass `-DNGIN_FOREST_OPENGL=ON` to require them or `OFF` for
a Vulkan-only Linux build. OpenGL tests require `NGIN_FOREST_WINDOW=ON`.
Add `-DNGIN_GRAPHICS_OPENGL_BUILD_TESTS=ON` for provider checks.

```sh
cmake -S Examples/Engine.Forest -B build/forest -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_FOREST_SOFTWARE=ON -DNGIN_FOREST_VALIDATION=ON -DNGIN_ENGINE_BUILD_TESTS=ON -DNGIN_PLATFORM_BUILD_TESTS=ON
cmake --build build/forest
ctest --test-dir build/forest --output-on-failure --no-tests=error
./build/forest/Engine.Forest
```

For offscreen use, `--capture view.ppm` writes an RGB frame and `--verify`
compares GPU-culling results with full geometry, checks changes in shadows,
wind, motion and world selection, then places and undoes a block. Comparisons count
pixels with a summed absolute RGB difference above 20 and tolerate up to
0.1% differing pixels for culling and undo. Use `--frames 15` for a bounded
window run. Normal playback does not read back the visibility counter or pixels.

Use `--capture view.ppm --trail-step 195` to capture a specific point along
the route. The player runs that many fixed 1/60 s gameplay updates using
the benchmark inputs before the first draw. Omit the step to capture the
opening. For repeatable art reviews, use steps 0 (opening), 68, 132, 195,
356 and 515 at matching resolution, lighting and wind settings.

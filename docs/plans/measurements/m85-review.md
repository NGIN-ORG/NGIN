# M8.5 Windows review · Alder Basin at walking height

**28 December 2026** · Renderer `37a7ec6541f3a206ad5985092a6f2ca8f2c12ca6`
· M8 control `b276f8d` · [Journal](../../journal/m85.md)
· [Flight](../../journal/m85/basin.mp4) · [Raw CSVs](m85-traces.zip)
· [Logs, settings and hashes](m85-win-4080.json)

## Where to look

[Stage the Windows player](../../../Examples/Engine.Meadow/README.md#run-on-windows).
The player uses High by default. From the overlook, press G, look down
and walk toward the river. Turn around and walk back up the slope.
At the trail, look straight up at the open sky. Try the cameras below
with and without `--grass 0`. Use `--tiles 2` to see page transitions.

```powershell
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
& $game --world reach --d3d12 --shot flight --width 2560 --height 1440
& $game --world reach --d3d12 --at 0 16 1.55 0 -29
& $game --world reach --vulkan --at -72 88 1.65 12 23
& $game --world reach --d3d12 --profile ultra --shot trail
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Basin -Api d3d12
```

The [material recipe](../../../Examples/Engine.Meadow/content/README.md#alder-basin-surfaces)
lists nine CC0 sets. We shipped 2K and 4K colour, 2K normals and 1K
packed scalars, plus a separate 2K spray atlas. The scan budget covers
169,171,008 bytes at High and Ultra and 47,536,192 bytes at Scalable.
The level selection occurs at load time. The 768 MiB High page cap covers
geometry and placement grids. Transient buffers, upload scratch, render
targets, pending work and fence retirement are additional costs. These
figures describe payloads. They do not measure total process or GPU memory.

## Native 1440p

Windows 11 Pro, Intel Core i7-13700KF, NVIDIA RTX 4080 16 GB, driver 617.42,
clang-cl 22.1.8 Release. One machine, no WSL. Each traversal launches a
fresh process, warms up eight presentations and records unpaced intervals
between Present calls. No upscaling or frame generation. These intervals
include CPU work and queue pacing. They do not measure scan-out. The host
remained available for development. The 2,000-frame runs cover the same
90 seconds of camera motion as the 10,000-frame run with five times the
travel per frame. Use the same sample count for comparisons.

### Authored reach

The reach covers 15.73 km² and contains 474,244 logical trees. All rows
use 2,000 intervals except `native1`, which uses 10,000. Times are ms.
Fallback counts the frames where at least one requested child was missing
and a coarser parent remained active.

| Trace | API and setting | fps | p50 | p95 | p99 | Max | Fallback |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| high | D3D12 High | 125.39 | 7.59 | 14.13 | 15.19 | 16.37 | 15 |
| native1 | D3D12 High, long run | 125.01 | 7.64 | 14.01 | 14.95 | 17.17 | 0 |
| vk | Vulkan High | 110.94 | 8.61 | 14.76 | 15.37 | 17.10 | 15 |
| scalable | D3D12 Scalable | 151.34 | 6.61 | 9.96 | 11.16 | 16.34 | 7 |
| ultra | D3D12 Ultra | 94.07 | 10.94 | 16.12 | 17.57 | 21.77 | 62 |
| bare | D3D12 High, grass disabled | 124.63 | 7.72 | 14.00 | 15.00 | 18.05 | 18 |
| mesh | D3D12 High, mesh | 124.62 | 7.75 | 14.26 | 15.28 | 17.63 | 24 |
| vkmesh | Vulkan High, mesh | 113.47 | 8.44 | 14.67 | 15.26 | 16.54 | 28 |

Both High runs at 2,000 frames met the 16.67 ms p95 and 20 ms p99 targets.
The price of the new detail is visible against the [M8 runs](m8-review.md).
The equivalent D3D12 row moved from 140.41 to 125.39 fps and Vulkan from
127.93 to 110.94. High stays the default. Ultra adds more pages, blades
and shadow resolution. The long High run uploaded 4.11 GB, evicted 1,577
pages and recorded one interval above 16.67 ms. No admission was denied.

The grass-off run changed p95 by 0.13 ms. Its slightly lower average
fps illustrates the limits of an isolated whole-flight comparison. Much
of the flight has no grass in range. The High run submitted a mean of
346,179 grass triangles and a peak of 1,694,232 per main view. The counter
includes templates later rejected in the vertex shader. These results
cannot isolate GPU time spent on a single near patch.

### Stress and low memory

The 10-million-stem stress population is synthetic. The renderer groups
distant crowns. No run submits ten million full trees each frame.

| D3D12 stress trace | fps | p95 ms | p99 ms | Maximum ms | Intervals above 33.3 ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| dense, High | 99.34 | 21.26 | 24.98 | 28.36 | 0 |
| stress-dry, High without reflections | 116.09 | 18.85 | 20.79 | 22.38 | 0 |
| stress-scalable | 120.15 | 16.26 | 18.08 | 101.83 | 7 |
| stress-scalable2 | 119.87 | 14.88 | 17.60 | 19.12 | 0 |
| stress-scalable3 | 112.67 | 16.04 | 18.30 | 242.32 | 6 |

High missed both percentile targets on the synthetic load even with
reflections off. Scalable met the percentile targets in all three trials,
but two had severe stalls. In the first trial frames 100–132 contained
seven long intervals without a change in uploaded bytes. Trial three
stalled at frames 835–839 and 862. Frame 836 took 242.32 ms with no
grass submitted, versus 8.18 ms on the second traversal at the same
position. These counters do not identify a cause. Retain the stress
case for a CPU and GPU timeline capture before claiming stable pacing.

The cold 128 MiB reversal ran 2,900 intervals with 14 fallback frames
and 932 evictions. The cold 64 MiB cut sequence visited nine positions
in 1,000 intervals with 23 fallback frames and 18 evictions. Both stayed
within budget and admitted pages without denials. Coarser geometry is
expected at these settings.

## What reached the screen

[Grass.py](../../../Examples/Engine.Meadow/tests/Grass.py) renders
`--at 0 16 HEIGHT 0 -75` twice per elevation at 1280 × 720, with the
field enabled and disabled. This counts changed RGB pixels, including
shadows, from 921,600 total. The camera footprint grows with altitude.
This is a sensitivity test for the terrain handoff, separate from motion.

| Height above ground | D3D12 | Vulkan |
| --- | ---: | ---: |
| 1.55 m | 905,505 | 904,696 |
| 10 m | 671,869 | 670,904 |
| 18 m | 330,303 | 328,509 |
| 22 m | 221,280 | 219,971 |
| 30 m | 113,599 | 113,243 |
| 45 m | 21,911 | 20,986 |
| 65 m | 4,207 | 4,273 |
| 80 m | 1,542 | 1,755 |
| 105 m | 74 | 77 |
| 135, 165 and 210 m | 0 | 0 |

Both APIs kept visible grass beyond the original 45 m cutoff. At 135 m
templates were still submitted but contributed no pixels in this pose.
The large decrease between 10 and 30 m merits an eye-level review in
motion. The [90-second flight](../../journal/m85/basin.mp4) is a 24 fps
H.264 presentation of a 1280 × 720 D3D12 render. Windows Media Foundation
decoded all 2,160 frames. Compression can obscure small changes. The
[journal](../../journal/m85.md#watching-the-handoff) records raw frame checks.

## Reproduction and checks

Use a fresh output directory and keep the window unobstructed. Vulkan
validation used Khronos 1.4.372 with the same process-local exclusion
of `VK_LAYER_OWE_EXTMEM` described in [M5.1](m51-review.md). The loader
warned about that exclusion. Benchmarks used no validation.

```powershell
$checks = 'Examples/Engine.Meadow/tests'
$out = 'build/my-m85'
$cases = 'high','vk','scalable','ultra','bare','mesh','vkmesh','reverse','cuts','dense','native1'
foreach ($name in $cases) { python -I "$checks/Traversal.py" $out --case $name }
$stress = '--world','stress','--d3d12','--shot','flight','--benchmark','2000','--width','2560','--height','1440'
& $game @stress --no-reflections --trace "$out/stress-dry.csv"
foreach ($id in 'stress-scalable','stress-scalable2','stress-scalable3') {
    & $game @stress --profile scalable --trace "$out/$id.csv"
}
& $game --d3d12 --world reach --shot flight --width 1280 --height 720 --film 24 --capture "$out/basin.ppm"
.\Examples\Engine.Meadow\tests\Check-Basin.ps1 -Film "$out/basin.ppm"
foreach ($api in 'd3d12','vulkan') {
    python -I "$checks/Streaming.py" $api
    python -I "$checks/Grass.py" $api
    python -I Tools/NGIN.Editor/tests/Basin.py $api
}
```

- The Windows CPU checks passed for terrain, placement, population,
  meshlets, coverage, both flight paths and the survey. The independent
  BC decoder tests passed. A second cook reproduced all four surface files.
- The GPU suite compared indexed, mesh and unculled views, checked the
  three proxy modes, changed texture and grass budgets independently and
  exercised override order and invalid options. Both APIs passed.
- The editor restored the original viewport after 30 play ticks and
  three project switches. Both MCP runs exercised teleport, pin and swap,
  overlays and saved edits. The player, preview and Hello.Native manifests
  validated. The CLI suite passed 766 assertions across 67 cases.
- An extracted Windows review package matched all 12 staged files and
  reproduced the D3D12 ground capture byte for byte. Vulkan Scalable and
  D3D12 Ultra also launched from that copy. The Alder Reach headless route,
  save checks and a five-frame River Tarn smoke test passed.

The [machine record](m85-win-4080.json) includes the names and hashes of
local builds and the review archive for identification. Rebuild them
from the player and preview manifests. Only the footage, screenshots,
cooked content, logs and traces accompany the source.

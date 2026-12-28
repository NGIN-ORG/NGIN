# M8 Windows review · Alder Basin

**28 December 2026** · Player and provider `7656b82137bb91b27c6b2df99e0b4f0868c5f398` ·
[Journal and images](../../journal/m8.md) · [Flight](../../journal/m8/basin.mp4) ·
[Raw traces](m8-traces.zip) · [Checks, output and SHA-256 digests](m8-win-4080.json)

## Five-minute review

1. [Stage the player](../../../Examples/Engine.Meadow/README.md#run-on-windows)
   and run the first command below. Look at the cliff rim as the camera
   rises, the nearer trees on the right at 16 seconds and the descent into
   the path at 84–90 seconds. The route reverses automatically.
2. Interrupt the route with right drag and WASD. Hold Shift to run
   across several tile boundaries. Use G to drop to eye height. Try the
   western hillside and the eastern ridge with the two coordinate commands.
3. At the alpine viewpoint compare `--tiles 1` and `--tiles 2` with
   the lit view. Change only the world to `stress` to see the cost of
   occupying every habitat.
4. [Open the editor](../../guides/ngin-editor-workspace.md#explore-alder-basin).
   Pin the current view, jump to a saved camera and swap back. Move the
   survey marker, undo, redo and save a working copy. The `--scene`
   option reads edited props. The standalone tour uses its own path.

```powershell
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
& $game --world reach --d3d12 --shot flight --width 2560 --height 1440
& $game --world reach --vulkan --at -1095 -530 55 130 -15
& $game --world reach --vulkan --at 1280 -2160 110 -155 -17 --cloud .64
& $game --world reach --d3d12 --shot alpine --tiles 2
& $game --world stress --d3d12 --shot alpine
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Basin -Api d3d12
```

## Decision

Keep indexed draws, clustered crowns, live near and wide shadows,
temporal reconstruction and the reflection pass for the default tour.
The indexed path had the smaller upload volume on both APIs. The
impostor path was faster in this trial. It uses two crossed silhouettes
and a top cutout, whereas the cluster path lets separate lobes extend
the outline. Prefer the latter for review near the tree line. The voxel
experiment groups crowns in occupied height bins with three cutouts per
bin. It does not ray march a density volume. Keep the two alternatives
available for comparison and retain visual sign-off as an open decision.

Keep the terrain, canopy rules and page cache in the example until a
second project exercises them. The editor remains a separate consumer
via its private v5 preview interface. Hosting two viewpoints here means
sharing geometry between a pinned and an active camera. Only the active
view renders. The world still needs a broader mix of unique meshes
and materials before generalising these numbers to a city or game.

## Hardware and method

Windows 11 Pro, Intel Core i7-13700KF, GeForce RTX 4080 16 GB, driver
617.42, clang-cl 22.1.8 Release, Ninja and CMake 3.31.4. One Windows
machine. No WSL runs. Vulkan validation used the local Khronos 1.4.372
layer. As in [M5.1](m51-review.md), the process excluded
`VK_LAYER_OWE_EXTMEM` and the loader reported that exclusion. Timing
used the same environment without requesting validation.

Native 2560 × 1440, unpaced, eight warm-up presentations then nearest-rank
percentiles of intervals between completed Present calls. No upscaling,
supersampling or frame generation. One traversal covers 90 seconds of
camera time irrespective of frame count. A 2,000-frame run advances the
camera five times as far per frame as a 10,000-frame run. Neither clock
measures scan-out. Other development activity on the machine was not
isolated. The trace is buffered until the end of each run.

### Five warm D3D12 traversals

Each run started a fresh process with settled pages at the first pose.
The 768 MiB geometry budget, quality 1, 2048² sun maps and default weather
were fixed. The time columns are milliseconds.

| Trace | fps | p50 | p95 | p99 | Maximum | Uploaded GB | Evictions |
| --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| native1 | 142.24 | 6.84 | 12.12 | 12.84 | 17.28 | 4.25 | 1,579 |
| native2 | 140.99 | 6.91 | 12.12 | 12.75 | 18.87 | 4.26 | 1,581 |
| native3 | 139.43 | 6.95 | 12.32 | 13.27 | 17.45 | 4.27 | 1,580 |
| native4 | 141.02 | 6.88 | 12.15 | 12.80 | 18.47 | 4.25 | 1,579 |
| native5 | 142.55 | 6.85 | 12.08 | 12.76 | 14.38 | 4.26 | 1,581 |

All five met the proposed p95 of 16.67 ms and p99 of 20 ms. Across
50,000 measured intervals no split waited for missing pages, no admission
was denied and no interval exceeded 33.3 ms. The printed peak parent
fallback includes the initial population before timing starts. A zero
fallback count says nothing about whether two representations match
in colour, lighting or shape.

### Comparison runs

One 2,000-frame run per row except where indicated. Fallback counts
frames with at least one requested split held on its parent. All rows
had zero denied admissions. The faster traversal deliberately stresses
prefetch, making the comparison with the longer runs important.

| Trace and change | fps | p95 ms | p99 ms | Maximum ms | Fallback frames |
| --- | ---: | ---: | ---: | ---: | ---: |
| cluster · D3D12 baseline | 140.41 | 12.23 | 13.28 | 14.88 | 24 |
| mesh · native mesh shader in direct view | 137.39 | 12.58 | 13.54 | 17.76 | 33 |
| impostor · crossed projections | 147.91 | 11.80 | 12.52 | 15.65 | 22 |
| voxel · occupied layers | 145.18 | 11.88 | 12.57 | 14.90 | 22 |
| raw · temporal filter off | 147.89 | 11.90 | 12.80 | 32.26 | 17 |
| vk · Vulkan indexed | 127.93 | 12.43 | 13.39 | 37.21 | 23 |
| vk2b · repeat | 130.86 | 12.55 | 13.24 | 14.52 | 23 |
| vk3b · repeat | 131.21 | 12.28 | 13.10 | 15.33 | 18 |
| vkmesh · Vulkan mesh shaders | 130.66 | 12.45 | 13.18 | 14.00 | 33 |
| sector · smaller footprint and route | 139.00 | 11.17 | 12.06 | 14.43 | 0 |
| dense · synthetic load | 118.04 | **17.10** | 18.38 | 19.66 | 48 |
| dry · synthetic load without reflections | 135.57 | 15.13 | 16.66 | 18.40 | 47 |
| reverse · 128 MiB, cold, two legs, 2,900 frames | 229.10 | 6.22 | 7.19 | 11.16 | 13 |
| cuts · 64 MiB, cold, ten stops, 1,000 frames | 273.20 | 4.97 | 6.58 | 8.64 | 26 |

**Outlier.** Vulkan indexed frame 105 took 37.2061 ms. The preceding
and following intervals were 13.6734 and 1.3309 ms. Resident bytes,
uploads, visible count, levels and blend count stayed fixed and no
requests were pending. The same pose took 13.1880 and 12.8957 ms on
repeat. These counters do not identify the cause. Retain the original
interval for correlation with GPU execution and Windows presentation.

**Synthetic load.** The default reflection pass pushed p95 above the
target on the synthetic route. Disabling just that pass met the target
in the second trial. The realistic landscape keeps its reflections.

## What was resident

A 1,024 m root subdivides down to 32 m cells. The coarse outer terrain
ring has no stems and adds no playable area. Four workers can hold up
to twelve jobs. The render thread installs up to six ready pages in a
batch, targeting 12 MiB. A single bigger page may travel alone, with a
32 MiB hard page limit. All measured batches stayed below 12 MiB.

| World | Area km² | Logical stems | Peak visible pages | Peak individual stems | Peak proxy groups |
| --- | ---: | ---: | ---: | ---: | ---: |
| sector | 1.048576 | 36,545 | 75 | 5,356 | 21,964 |
| reach | 15.728640 | 474,244 | 100 | 5,578 | 46,076 |
| stress | 15.728640 | 10,000,000 | 100 | 18,228 | 72,704 |

Independent maxima from the indexed 2,000-frame traces. The last three
columns count submissions after CPU page culling in the direct view.
Cross-fades can submit both levels. These counters do not measure unique
visible crowns or covered pixels. The synthetic population includes
wet and steep ground. The procedural survey sampled all 983,040 four-metre
candidate cells and matched the root and sector totals.

Peak resident geometry stayed within the selected cap. It includes
vertex, index and optional meshlet data. CPU jobs, upload heaps, retired
resources, textures and frame targets have separate lifetimes outside
that accounting. This does not establish a total VRAM bound. The two
short cold tests deliberately cap detail, with no individual stems
submitted at 64 MiB. The early 128 MiB trial and its correction are
preserved as q3 and q5. Their matching 1,450-frame route predates
the final terrain changes.

### Extended reduced-budget test

The endurance trace covers 20 alternating traversals at 24 samples per
second of camera time. Those 43,200 unpaced presentations represent
30 minutes of travel in **189.75 seconds of measured wall time**.
The 128 MiB cache reached 134,217,720 bytes. Across 9,481 loads and
9,355 evictions it denied no admissions. The coarser parent remained
visible during pending splits on 35 frames. D3D12 p95 was 6.26 ms,
p99 was 7.17 ms and the slowest interval was 23.15 ms. The Windows
process peak working set sampled once a second reached 283,750,400
bytes. This exercise covers rapid reuse. The separate 30-minute
wall-clock soak is still outstanding.

## Reproduce the checks

After [staging](../../../Examples/Engine.Meadow/README.md#run-on-windows),
run the [focused checks](../../../Examples/Engine.Meadow/README.md#repeat-the-checks).
The following commands reproduce the timing matrix and additional trials
in a fresh directory. Leave the benchmark window open and at its requested
dimensions. Run the tests separately from GPU validation.

```powershell
$out = 'build/basin-measurements'
python -I Examples/Engine.Meadow/tests/Traversal.py $out
$opts = @('--shot','flight','--width','2560','--height','1440')
& $game @opts --world stress --d3d12 --no-reflections --benchmark 2000 --trace "$out/dry.csv"
& $game @opts --world reach --vulkan --benchmark 2000 --trace "$out/vk2b.csv"
& $game @opts --world reach --vulkan --benchmark 2000 --trace "$out/vk3b.csv"
& $game @opts --world reach --d3d12 --cold --budget 128 --laps 20 --benchmark 43200 --trace "$out/endurance.csv"
& $game --d3d12 --world reach --shot flight --width 1280 --height 720 --film 24 --capture "$out/basin.ppm"
.\Examples\Engine.Meadow\tests\Check-Basin.ps1 -Film "$out/basin.ppm"
```

The archive contains CSVs for the main timing matrix, the extra trials
and two earlier reversal probes. To audit the main matrix after extraction,
run `python -I Examples/Engine.Meadow/tests/Traversal.py DIRECTORY --audit`.
The 24 fps film uses its own clock and live streaming. The journal includes
two adjacent raw frames and the Windows Media Foundation H.264 encode.
The [continuity probe](../../../Examples/Engine.Meadow/tests/Continuity.cpp)
reported one 80 × 80 block change above 10% of full brightness in
310,896 consecutive-frame comparisons and no reversing pulses above
that line. It is a screening tool for abrupt changes. The raw sequence
was discarded after hashing, encoding and checking all 2,160 decoded
frames. The terrain and plant functions use deterministic keys. Worker
completion and the precise frame when a page becomes available can vary.

### Results beyond the flight

- The [coverage test](../../../Examples/Engine.Meadow/tests/Coverage.cpp)
  checked the full sample interval at every leaf as views jumped and a
  second eye joined and left. The time bound on each fade and the geometry
  budget held at 128 and 768 MiB. Additional CPU checks passed for terrain
  seams, 10,800 flight poses, generation, population, cluster packing and
  capability fallback.
- Both APIs passed 12 settled image checks each at 800 × 450 with
  validation. Within each API, the sector overlook, held-out slope and
  synthetic alpine captures were byte identical across indexed, mesh
  and unculled indexed paths. CPU page rejection reduced submitted
  triangles across all views from 14,027,764 to 7,688,529 at the sector
  overlook. The three proxy modes produced distinct images. Settled
  captures do not use temporal reconstruction.
- The native editor passed 38 tests, including the shared-pack scene
  regression. Both backends passed preview verification and the live
  Basin command test for teleport, pin, swap, overlays and saved edits.
  The measured lit position change to offscreen completion had p95
  13.45 ms on D3D12 and 12.29 ms on Vulkan over 60 samples each.
  The existing Alder Reach player, editor and headless simulation agreed.
  The CLI suite passed 766 assertions in 67 cases. Hello.Native,
  Engine.Meadow, Meadow.Preview and NGIN.Editor manifests validated.
- The [content notice](../../../Examples/Engine.Meadow/content/NOTICE.txt)
  and ProcThreeTree licence accompany the player. The existing kit supplies
  bark, a source leaf atlas and a crown bake. No reference screenshot
  is a material, sky or background in the game.
- The extracted Windows player ran from a separate working directory
  with validation on both APIs. Each completed 45 mesh-shader frames
  with temporal filtering and verified the five-object authored scene
  with the indexed path. Repeated inputs produced identical pixels.

### Open review items

Inspect the dither on the ridge, grass from above, exposure in the shade
and the eastern rock face. The tests cannot prove that every observer
will find every LOD change invisible. Keep the synthetic reflection
cost and Vulkan outlier visible. The proposed release gates still need
independent CPU and GPU timelines, per-pass data, scan-out pacing,
full memory accounting, more hardware, a wall-clock soak and visual
approval. This is a Windows review build.

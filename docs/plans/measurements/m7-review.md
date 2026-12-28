# M7 Windows review · River Tarn and Pier 07

**28 December 2026** · Source `fce5fcda8ced1a0e18266be9d8fd2b1e5dc86e14` ·
[Illustrated journal](../../journal/m7.md) · [Flight clip](../../journal/m7/river-tarn.mp4) ·
[Commands, program output and SHA-256 digests](m7-win-4080.json)

Windows 11 Pro, Intel Core i7-13700KF, NVIDIA RTX 4080, driver 617.42,
clang-cl 22.1.8 Release, Ninja and CMake 3.31.4. One Windows machine.
As in [the previous investigation](m51-review.md), Vulkan validation
used the local Khronos 1.4.372 layer with `VK_LAYER_OWE_EXTMEM` excluded
in the test process. The loader printed the corresponding warning.
The stock layer combination, other GPUs and WSL were not tested.

## Five-minute review

1. Stage [Engine.Meadow](../../../Examples/Engine.Meadow/README.md#run-on-windows)
   and [Engine.Quay](../../../Examples/Engine.Quay/README.md#walk-the-quay).
   Each player has its own output directory.
2. Run the flight below. Watch the foreground leaves at the start,
   the valley bend at 9.5 seconds and the shadow boundary on landing.
   Take over with right drag and WASD, **G** for ground height, **R** to restart.
3. At the overlook, compare the light at 0 and 16 seconds. Try the
   low sun and wet surfaces. Compare the river with and without the
   mirror. Check the ridges for repeating crowns and aliasing.
4. Walk straight towards the workshop door and press **E**. Turn from
   the moving lamp to the wet glass. Go outside, close the door and look
   back at the water. Use `--replay` for the same route every time.
5. In the native editor with `-Scene Meadow`, use F1 to select
   **Weather / Last light**. The [command host](../../guides/ngin-editor-automation.md)
   can apply the same changes. Use `view.weather.day` to restore midday.
   This exercises the live Alder Reach provider, separate from the
   standalone landscape and harbor.

```powershell
$meadow = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
$quay = '.\build\players\Engine.Quay\stage\bin\Engine.Quay.exe'
& $meadow --d3d12 --shot flight --width 2560 --height 1440
& $meadow --vulkan --shot ravine --elevation 9 --azimuth 167 --wetness 0.6 --exposure 1.65 --quality 2
& $meadow --d3d12 --shot river
& $quay --d3d12
& $quay --vulkan --validation --replay
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Meadow -Api d3d12
```

## Method

The player measures wall time between successive returns from Present
at native 2560 × 1440, unpaced, after eight warm-up frames. Validation,
capture and supersampling are off during timings. Startup, content
generation and final drain are outside the timed interval. These rates
include CPU work, queuing and presentation. They cannot isolate GPU pass
times. Percentiles are per run. Each pair below preserves run order.

## River Tarn

The default is balanced weather, two 2048² directional maps and a
mirrored bank pass. All 360-frame runs visit the same camera and clock
points over 18 simulated seconds. Near shadows update on every frame.
The wide map updates after 0.125 seconds of wind motion. Including warm-up,
the default did 368 near and 120 wide updates. The simplified wide pass
substitutes crossed silhouettes for dense leaves, keeps trunks and skips
grass. It runs every frame to compare against full redraw.

| 360 presents | FPS | p95 ms | p99 ms |
| --- | ---: | ---: | ---: |
| D3D12 default | 153.5 / 154.1 | 8.38 / 8.50 | 9.02 / 8.93 |
| Vulkan default | 141.9 / 147.9 | 9.00 / 8.71 | 9.98 / 9.86 |
| D3D12 quality 0 | 171.2 / 160.4 | 7.77 / 8.25 | 8.49 / 9.14 |
| D3D12 quality 2 | 135.5 / 134.5 | 9.61 / 9.85 | 10.36 / 10.68 |
| D3D12 without bank mirror | 164.1 / 164.9 | 8.11 / 8.20 | 8.87 / 8.60 |
| D3D12 full live shadows | 130.4 / 129.4 | 9.61 / 9.62 | 10.50 / 10.30 |
| D3D12 proxy shadows | 143.5 / 146.1 | 8.62 / 8.61 | 9.29 / 9.13 |
| D3D12 frozen wind, cached | 158.1 | 8.02 | 8.68 |
| D3D12 frozen wind, live | 134.6 | 9.07 | 9.47 |
| D3D12 wet, low sun, double wind | 143.7 | 9.18 | 9.73 |
| Vulkan overcast, wet, extra fog | 148.1 | 8.88 | 9.59 |

Quality 0 replaces the volume with a thin cloud layer and skips the bank
mirror and contact pass. Balanced integrates up to 36 view steps and
three lighting steps per occupied sample at one third width and height.
Fine uses 60 and five at half width and height. The projected cloud
transmission map rises from 256² to 512², and the mirror resolution
changes too. The quality rows compare complete configurations.

**Longer check.** At 1,080 presents, about 60 samples per simulated
second, D3D12 measured 154.1 fps, p95 8.34 ms, p99 8.95 ms, max 9.53 ms.
Vulkan measured 153.3 fps, p95 8.39 ms, p99 9.11 ms, max 12.46 ms.
There were 135 wide updates in 1,088 frames on each API. Changing sample
count changes the fraction of cached frames. Compare modes at equal counts.

**Outliers.** A development run before region culling recorded a
163.36 ms interval. Three isolated reruns of that build peaked at
9.38, 9.34 and 9.47 ms. On the final build the first 360-frame D3D12
run still had a 32.76 ms interval. The cause is unresolved. The raw
output retains these runs. No claim of hitch-free playback follows.

**Visibility.** At `23c01fb` we compared the same sorted index buffers,
with and without rejecting whole landscape regions in each view.

| 360 presents | With rejection, FPS | `--no-cull`, FPS |
| --- | ---: | ---: |
| D3D12 | 150.1 / 152.4 | 146.2 / 146.8 |
| Vulkan | 151.9 / 150.6 | 145.3 / 146.0 |

The mean across all submitted frames including warm-up fell from
18,995,786 to 15,796,911 scene triangles per frame (16.8%). Counts
include instances and all shadow and mirror draws. Fullscreen passes
are excluded. All geometry remains resident. This comparison keeps
tree instance culling active and does not change LOD.

**Cost on the existing course.** The M6 `7c54a16` control measured
273.7 fps, p95 4.57 ms for one 240-present D3D12 run on Alder Reach.
The same camera keys now measured 197.5 / 198.5 fps, p95 6.42 / 6.15 ms.
That regression applies to the complete lighting change. It remains a
reason to preserve the cheaper quality mode and profile individual passes.

## Pier 07

The second player samples the whole 570-tick trip at 240 unpaced
presents. Both the paving and water have separate HDR planar reflections.
The default divides each dimension by two. With full-size reflections,
Vulkan took the largest hit. Keep the two APIs' results separate
until the cause has been profiled.

| API and reflection size | FPS | p95 ms | p99 ms |
| --- | ---: | ---: | ---: |
| D3D12 half | 542.0 / 558.7 | 4.02 / 3.85 | 4.57 / 4.65 |
| D3D12 full | 473.2 / 471.2 | 3.72 / 3.82 | 5.06 / 4.54 |
| Vulkan half | 724.5 / 702.5 | 2.47 / 2.55 | 3.00 / 3.14 |
| Vulkan full | 309.9 / 280.0 | 4.78 / 5.46 | 5.13 / 5.94 |

Inspect the door edge and the window reflections in motion. The pendant
has one mapped shadow. Other lamps can leak around objects. The diffuse
bounce term is authored, adaptation follows position and glass does not
refract the room. Keep [traced comparisons](../ngin-rendering-research.md#lighting-comparison)
open until the graphics backend can measure acceleration structure costs.

## Checks and evidence

- The CLI suite passed 67 cases with 766 assertions. TEMP and TMP pointed
  at LocalAppData/NGIN/Tests for the test process. The CLI validated
  Hello.Native, Engine.Meadow, Meadow.Preview, Meadow.Replay, Engine.Quay
  and NGIN.Editor. Release staging included both version 4 editor providers.
- All 38 editor tests and six Porto Lume tests passed. Meadow and Briar
  both passed editor verification with validation on Vulkan and D3D12.
  [Parity.py](../../../Examples/Engine.Meadow/tests/Parity.py) checked
  live MCP presets, invalid weather patches, save cleanliness, pose and
  collision undo and agreement with the 540-tick game and headless replay.
- [Weather.py](../../../Examples/Engine.Meadow/tests/Weather.py) passed
  on both APIs. It checked the film start and frame count, rejected
  invalid inputs, froze the meadow, compared shadow refresh counts and
  exercised the independent lighting controls. On each backend, two
  flight poses, the river and the shaded tree matched their full
  submissions byte for byte at 640 × 360. There is no cross-API byte
  equality requirement.
- The player repeats a capture, shifts the centre ray by a quarter pixel
  and advances time by 0.85 s under `--verify`. At the fine supersampled
  1920 × 1080 overlook, the shift changed 22,134 of 2,073,600 pixels by
  more than 32 luma levels. The p99 difference was 33. At the 1440 × 810
  supersampled river those numbers were 792 of 1,166,400 and 13.
  Detail density and output resolution differ. The probe measures local
  sensitivity, with real edge motion included. It cannot certify stability.
- Pier 07 passed the headless door checks, 570-tick replay and offscreen
  verification on both APIs. The D3D12 pier capture changed 149,330
  pixels for the door, 160,487 for wetness and 258,599 for lamp motion
  at 1440 × 810. See [the controls](../../../Examples/Engine.Quay/README.md#reproduce-the-shots).
- The journal's first development images precede the final revision.
  `control.png` is M6, `first.png` predates `3565194`, `crosses.png`
  is from `3565194`, and `pier-first.png` predates `15c187d`. Final
  valley stills use the renderer at `23c01fb`. The film adds fixed-step
  capture at `fce5fcd`. The raw JSON identifies the final staged binaries,
  images, film and uncompressed P6 source by hash. The compressed clip
  is for viewing. Use the [capture command](../../../Examples/Engine.Meadow/README.md#river-tarn)
  for a fresh original.

## Reproduce

After staging, run the following in a Windows developer shell with the
appropriate validation layers installed. The raw JSON lists every flight
variation under `meadowRuns`. Use the same device, dimensions, warm-up
and frame count within a comparison.

```powershell
foreach ($api in 'd3d12','vulkan') {
    python -I Examples/Engine.Meadow/tests/Weather.py $api
    & $meadow "--$api" --shot flight --benchmark 360 --width 2560 --height 1440
    & $meadow "--$api" --shot flight --benchmark 1080 --width 2560 --height 1440
    & $quay "--$api" --validation --replay
    & $quay "--$api" --reflection-divisor 2 --benchmark 240 --width 2560 --height 1440
}
python -I Examples/Engine.Meadow/tests/Parity.py
```

The parity check also needs the staged replay and a freshly built Meadow
editor provider. The project [readme](../../../Examples/Engine.Meadow/README.md#verify-the-route)
includes the commands. Rebuild both preview libraries when moving from M6.

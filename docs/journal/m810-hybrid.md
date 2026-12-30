# Sponza experiment · Revisiting the same shadow

29 December 2026 · [Journal](README.md) · [M8.10](m810.md) ·
[Measurements, flags and hashes](../plans/measurements/m810-hybrid-win-4080.json)

In daylight Sponza, the dark end of the arcade can change as you walk past
a column. With the sun fixed, the same view on the return trip should
receive the same indirect light. We tried anchoring the surface estimate
to a stationary grid of irradiance probes. **Keep the hybrid available for
review and leave the surface cache as the default.** The hybrid reduced
variation on all four walks, but it also lost some of the shape of the
light under the arches.

| Surface cache | Dense hybrid |
| --- | --- |
| [![Daylight atrium, right curtain](m810-hybrid/atrium-surface.png)](m810-hybrid/atrium-surface.png) | [![Same curtain with dense hybrid](m810-hybrid/atrium-hybrid.png)](m810-hybrid/atrium-hybrid.png) |
| [![Dark arcade at the far end of the courtyard](m810-hybrid/arcade-surface.png)](m810-hybrid/arcade-surface.png) | [![Same arcade with dense hybrid](m810-hybrid/arcade-hybrid.png)](m810-hybrid/arcade-hybrid.png) |
| [![Shadowed side aisle](m810-hybrid/aisle-surface.png)](m810-hybrid/aisle-surface.png) | [![Same side aisle with dense hybrid](m810-hybrid/aisle-hybrid.png)](m810-hybrid/aisle-hybrid.png) |

*Frame 48, fixed clock, 960 × 540 D3D12, default exposure and AA, no
added lamps. Look at the transition across the upper vaults and the
floor in the side aisle. These are ungraded captures of the player output.
The motion measurements below use separate sequences.*

## What changed

The [resolve shader](../../Packages/NGIN.Renderer.Terrain/shaders/CacheCompose.ps.hlsl)
reprojects surface lighting first and saves only that estimate in the
surface history. A second lookup samples the stationary building field at
the receiver position and material normal. Both paths estimate the same
diffuse light. The [blend](../../Packages/NGIN.Renderer.Terrain/shaders/Hybrid.hlsli)
works in linear light before albedo and direct lighting. It leaves outdoor
receivers on the surface path. The two estimators share ray geometry.

The first trial gave well-supported patches 35% weight. On the arcade
walk the return error fell from 1.180 to 0.403. But the count of unusually
bright pixels in dark regions rose from 37 to 150. A stable leak still
lights the wrong surface.

We bounded probe luminance relative to the local surface estimate while
preserving probe hue. At the test setting the ceiling is 1.28 times surface
luminance plus 0.003 in linear units. Low patch support reduces the surface
weight. The ceiling is a heuristic and can suppress genuine bounce. On the
original grid 47 bright outliers remained. Doubling each axis brought that
to 28. Sponza then has 98,304 probes instead of 12,288 and needs 18 MiB
instead of 2.25 MiB for the field, in addition to the live cache.

| Standard probes alone | 128-path hardware reference |
| --- | --- |
| [![Probe-only arcade](m810-hybrid/arcade-probes.png)](m810-hybrid/arcade-probes.png) | [![Noisy path-traced reference](m810-hybrid/arcade-reference.png)](m810-hybrid/arcade-reference.png) |

Probe-only lighting reproduced every matched crop exactly on these
fixed-light walks. It also produced 335 bright outliers in the arcade
and broad dark patches under the vaults. Doubling the probe grid alone
cut that count to 32. Density accounts for much of the improvement.
Adding the cache to dense probes improved the arcade reference error from
5.76 to 4.17 at a substantial cost.

## Did the shadows hold still?

Each cell gives **surface → dense hybrid** in 8-bit display luma levels.
The same camera travels sideways 35 cm and back over 65 frames. We compare
18 exact pairs of positions, skipping startup and the turnaround. A separate
held camera measures mean absolute changes between adjacent frames 17–48.
The reference column compares the last held frame to a single noisy
128-path still. It measures agreement with that image, with no claim of
ground truth.

| Region | Held change | Return error | Reduction on return | Reference error |
| --- | ---: | ---: | ---: | ---: |
| Atrium curtain | 0.0131 → 0.0058 | 0.286 → 0.165 | 42% | 0.89 → 1.08 |
| Side aisle | 0.0167 → 0.0081 | 0.388 → 0.189 | 51% | 1.56 → 1.81 |
| Arcade | 0.0399 → 0.0181 | 1.180 → 0.557 | 53% | 3.07 → 4.17 |
| Gallery | 0.0184 → 0.0108 | 0.467 → 0.261 | 44% | 1.61 → 2.06 |

The arcade's 99th percentile return difference fell from 8 to 5 levels.
Bright outliers count pixels above the reference by more than 25 levels
where both the direct-only and reference images are below 35. This is a
leakage warning. It cannot identify the cause of an individual pixel.
All control sequences and stills matched the pre-experiment build by hash.

Increasing the surface weight to 60% improved arcade reference agreement
to 3.43 while raising return error to 0.785. A quarter-resolution cache
with the standard probe grid came close to the original GPU budget but
gave 0.885 return error, 5.03 reference error and 52 outliers. Using
256 rays per dense probe brought return error to 0.515 and reference error
to 3.73. The refresh cost makes that a poor fit for changing lights.

## What does it cost?

GI pass GPU milliseconds on an RTX 4080, Windows Release, inline ray
queries. Each pair is **D3D12 / Vulkan**. The desktop was shared during
testing. Small timing differences may be noise.

| GI mode | Fixed atrium, 1600 × 900 | Arcade walk, 960 × 540 | Moving sun, 960 × 540 |
| --- | ---: | ---: | ---: |
| Surface | 1.105 / 1.071 | 0.808 / 0.798 | 0.529 / 0.489 |
| Probes | 0.147 / 0.156 | 0.061 / 0.067 | 0.330 / 0.300 |
| Dense probes | 0.161 / 0.174 | 0.073 / 0.078 | 2.285 / 2.068 |
| Hybrid | 1.277 / 1.217 | 0.863 / 0.815 | 0.849 / 0.790 |
| Dense hybrid | 1.294 / 1.338 | 0.825 / 0.851 | 2.668 / 2.892 |
| Dense hybrid, 256 rays | unmeasured | 0.810 / 0.840 | 9.073 / 7.722 |

The fixed atrium uses the median of three run medians, eight warm-up
frames then 160 measured frames each. Median D3D12 present intervals were
2.48 ms for surface and 2.75 ms for dense hybrid. The two offscreen tests
report a single median each, including initial construction. The walk
reuses the field. The 12-frame sun sweep moves the sun four degrees and
forces a full rebuild on every frame. The underlying surface cache also
changes its history policy when the sun moves. Compare modes within each
column. All hybrid rows use 64 rays per probe unless marked.

## Try it

From a staged Windows Release build, run these from the repository root.
The [measurement script](../../Examples/Engine.Meadow/tests/Hybrid.py)
needs NumPy and an inline-query GPU for the reference image.

```powershell
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
& $game --d3d12 --demo sponza --indirect hybrid --probe-density 2
& $game --d3d12 --demo sponza --shot arcade --indirect hybrid --probe-density 2
& $game --d3d12 --demo sponza --at -10 3.9 1.53 80 -2 --indirect hybrid --probe-density 2
python Examples/Engine.Meadow/tests/Hybrid.py --out build/hybrid/repeat
& $game --d3d12 --demo sponza --shot atrium --indirect hybrid --probe-density 2 --width 1600 --height 900 --benchmark 160 --gpu-timings
& $game --d3d12 --demo sponza --shot arcade --indirect hybrid --probe-density 2 --width 960 --height 540 --sequence 12 --sun-sweep 4 --capture build/hybrid/repeat/sun.ppm --gpu-timings
```

Press **P** for surface, **P** again for probes, **H** for hybrid and
**I** for lighting diagnostics. Allow history to settle after switching.
The [probe tests](../../Examples/Engine.Meadow/tests/ProbeFields.py) check
the zero-detail endpoint, emitter changes, chapel door movement and
compute traversal on both APIs. Forcing equal patch budgets gave a
hardware/compute indirect difference of 0.0053 display levels.

The next experiment should test probe visibility at thin partitions and
update a bounded subset of probes per frame. Repeat the walk and the sun
sweep, including a sudden change of lighting to measure how long stale
light persists. Keep the current surface control for comparison.

*Screenshots use Crytek Sponza by Frank Meinl, Crytek, via Morgan McGuire,
[CC BY 3.0 and adaptation notes](../../Examples/Engine.Meadow/content/sponza-NOTICE.txt).*

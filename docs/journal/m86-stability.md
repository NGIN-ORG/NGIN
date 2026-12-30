# M8.6.3 · The striped floor

29 December 2026 · [Previous experiment](m86.md) ·
[Watch before and after](m86/stability.mp4) ·
[Run the player](../../Examples/Engine.Meadow/README.md#surface-cache-lighting) ·
[Commands, hashes and logs](../plans/measurements/m86-stability-win-4080.json)

The live player exposed what our still comparison missed. Light crawled
over stationary stone. A bright rectangle appeared at the end of a dark
aisle. Could we remove that boundary and reduce flicker without increasing
the four paths per live patch?

**All Sponza images and footage** use Crytek Sponza © 2010 Frank Meinl,
Crytek, via Morgan McGuire. Adapted for NGIN under
[CC BY 3.0](../../Examples/Engine.Meadow/content/sponza-NOTICE.txt).

## The apparent cutoff

| Original | Revised |
| --- | --- |
| ![Bright striped floor in the aisle](m86/grazing-before.png) | ![Continuous shading along the floor](m86/grazing-after.png) |

*Look just below the pedestal at the far end. These are our own captures
from a reconstruction of the reported view. They use the same camera and
four paths, without temporal history. Open the originals to see individual
rows. The remaining warm speckles show why one frame is insufficient.*

The [upsampler](../../Packages/NGIN.Renderer.Terrain/shaders/CacheCompose.ps.hlsl)
had a hard threshold on the depth difference between a pixel and the
nearest half-resolution samples. On the floor the difference could exceed
the threshold across a single pixel even though both samples lay on the
same plane. Alternate rows lost all valid neighbors and fell back to
ambient sky. Extending the ray range alone would have left the stripes.

We now reconstruct the separation along the surface normal, weight
compatible neighbors and evaluate the filtered spherical harmonics with
the full-resolution normal. Architecture also has its own 44–55 m fade
and fixed 16 cm patch size. The streamed landscape keeps its 24–40 m fade.

The pair used `--demo sponza --at -10 3.9 1.53 80 -2 --width 1504 --height 834 --rays 4`.
In the 18 × 12 pixel floor sample starting at (884, 455), mean absolute
change between consecutive row means dropped from **10.41 to 0.22** on
the 8-bit RGB scale. The automated test samples the same area at 640 × 360.

## Why the stills passed

Our original stills traced 32 paths per hardware patch with history
reset. Two identical captures tested reproducibility. They could not
detect changing winners or the accumulation of error in live frames.
The new [sequence mode](../../Examples/Engine.Meadow/README.md#measuring-stability)
freezes scene time, retains live history and can slide the camera.

[**Watch the 20-second comparison**](m86/stability.mp4). Original on the
left, revised on the right. Every four seconds the shot changes from the
courtyard to the side aisle, a 60 cm lateral slide, the chapel and the
trail. The first frames show the cache filling. Each half is 640 × 360.
All 320 pairs were encoded at 16 fps for inspection, with 12 pixels of
padding above and below. H.264 compression can hide fine differences.
The numbers below come from the original PPM streams.

| Camera | Mean change before | Mean change after | Reduction |
| --- | ---: | ---: | ---: |
| Courtyard | 0.875 | 0.194 | 78% |
| Dark aisle | 0.288 | 0.089 | 69% |
| Chapel | 2.302 | 0.583 | 75% |
| Woodland trail | 6.664 | 2.533 | 62% |
| Aisle slide | 0.763 | 0.547 | 28% |

For each run we discarded the first 32 frames. For the remaining 31
successive pairs we averaged the absolute per-pixel difference of
0.2126 R + 0.7152 G + 0.0722 B on 8-bit display values. One run per pose
and version, D3D12, two path segments, 131,072 slots. The slide includes
real scene motion. A reduction there can also reflect blur. This test
does not measure ghosting independently.

## What was missing

We revisited Rasmus Rønn Nielsen's Unity talk *Scaling Realtime Global
Illumination Across Every Device*. The page numbers below count PDF pages,
including the title. Our implementation uses these ideas selectively.

- **Patch identity, pages 23 and 29–33.** Our single-slot hash allowed
  unrelated surfaces to compete for history each frame. Unity uses a
  lookup structure and a ring. Our [bounded alternative](../../Packages/NGIN.Renderer.Terrain/shaders/CacheKeys.cs.hlsl)
  keeps four distinct ordered keys per bucket. History follows the key
  when it moves between slots. Bins now center on zero so small normal
  changes on flat walls do not constantly flip their keys.
- **Temporal filtering, pages 78–79.** The previous moving average had
  a fixed limit of 16. The [revised estimator](../../Packages/NGIN.Renderer.Terrain/shaders/Bounce.hlsli)
  tracks running luminance variance, limits bright outliers and uses 32–96
  history samples under steady light. It traces from actual samples while
  reconstructing around their running centroid. Gradual sun motion shortens
  history. Cuts and explicit light changes invalidate it. Adjacent forest
  region swaps retain compatible history.
- **Reconstruction, pages 80–83.** We had converted directional coefficients
  to RGB too early. Both spatial passes now preserve all three sets of
  coefficients. The receiver evaluates them after geometry-aware upsampling.
  The search for neighbors is still a bounded grid. We have not implemented
  Unity's stochastic search or its off-screen bounce allocation.
- **A separate landscape fault.** With GI disabled the trail still measured
  6.665, while the courtyard measured zero. We were including sampling
  jitter in the motion of the resolved image and treating thin coverage
  changes as lost history. Correcting reprojection alone brought the GI
  trail to 5.777. The [coverage test](../../Packages/NGIN.Renderer.Terrain/shaders/Reconstruct.ps.hlsl)
  now permits reuse at almost stationary edges if the old depth remains
  in the local neighborhood. The final result was 2.533. Architecture
  also stops subtracting terrain jitter from unjittered positions.

## Colored emission

![Four luminous globes lighting the stone vault](m86/emission.png)

*Use the emission shot and press L. Watch the red pillar, the blue window
surround and the green light on the second vault. The original Sponza
cameras keep their original geometry and sunlight.*

| Emission off | One path segment |
| --- | --- |
| ![Globes disabled](m86/emission-off.png) | ![Globes with one path segment](m86/emission-one.png) |

*The same gallery at 1280 × 720 with sunlight intensity 0.16. Compare
the top image at two segments with the shorter paths. The effect of the
source itself is stronger than the difference from one extra bounce.*

The [new shot](../../Examples/Engine.Meadow/src/Sponza.cpp) constructs
four luminous spheres on stepped stands. Rasterization and light sampling
share their positions, colors and radii. We estimate the projected solid
angle explicitly at receivers and secondary hits. This avoids waiting for
a random ray to hit a small source. We skip the duplicate energy when a
traced path hits the sphere. A single visibility ray approximates shadowing
and the angular estimate assumes a source above the receiver horizon.
This is a specialized sphere estimator. It does not cover arbitrary
emissive meshes. With punctual lights disabled, tests verify red and blue
response on stone outside the visible globes.

## Cost and limits

Windows 11 x64, Core i7-13700KF, RTX 4080 driver 617.42, clang-cl Release.
The baseline is `a0d9e33` with just the sequence harness from `5cf2d62`.
The revised build and assets are `3cdc2a3`. The [measurement record](../plans/measurements/m86-stability-win-4080.json)
identifies the raw sequences, streaming trace and packaged player by hash.
Windows D3D12 and Vulkan passed the lighting suite and the Basin editor
checks. The suite also compares forced software traversal and hardware
queries on the same GPU.

| Native 1440p D3D12 | Original p95 | Revised p95 |
| --- | ---: | ---: |
| Sponza arcade | 3.07 ms | 4.09 ms |
| Chapel | 12.49 ms | 13.55 ms |
| Trail | 8.85 ms | 10.89 ms |
| Flight | 14.74 ms | 14.97 ms |
| Emission | New shot | 3.93 ms |

The original times come from the [first review](m86.md#frame-cost-and-review).
One unpaced run per view with eight warm-up intervals, then 240 frames
or 2,000 for the flight. Six revised flight frames exceeded 16.67 ms,
with a maximum of 22.69 ms. The two patch histories and ownership table
now use 25 MiB. The two half-resolution directional filter targets add
84.375 MiB at 1440p, up from 28.125 MiB. These are buffer sizes, excluding
allocation overhead, geometry and other render targets.

The remaining problems are visible noise on fresh surfaces, potential
lag when lighting changes, finite bucket capacity and shimmering foliage.
The next review should test rapid turns, window edges and changes of
lighting during travel. How much history can we retain without leaving a
trail behind a moving shadow?

[Next experiment · The first two frames](m86-refinements.md)

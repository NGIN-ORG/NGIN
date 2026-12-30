# M8.6.3 · The first two frames

29 December 2026 · [Previous experiment](m86-stability.md) ·
[Watch the comparison](m86/refinements.mp4) ·
[Run the scenes](../../Examples/Engine.Meadow/README.md#surface-cache-lighting) ·
[Commands, measurements and hashes](../plans/measurements/m86-refinements-win-4080.json)

Stand under the arcade and turn past a column. For a moment there is no
history on the newly revealed stone. Our previous test threw away the
first 32 frames. This time we kept the first frame and asked whether we
could improve it without paying for twice as many rays on every update.

| Previous player | Revised player |
| --- | --- |
| ![First frame in the Sponza courtyard](m86/cold-before.png) | ![First frame with extra paths on newly visible surfaces](m86/cold-after.png) |

*Look at the stone above the red curtain and the underside of the arch.
These are the first live frames at 640 × 360, without accumulation.
The remaining mottling is visible on the walls. Open the originals to
inspect individual pixels.*

All Sponza images and footage use Crytek Sponza © 2010 Frank Meinl,
Crytek, via Morgan McGuire. Adapted for NGIN under
[CC BY 3.0](../../Examples/Engine.Meadow/content/sponza-NOTICE.txt).

## Which change mattered?

The biggest first-frame gain came from spending more rays exactly where
we lack history. On hardware queries, a new patch gets eight paths for
each of its first two updates, then four. With the new renderer and a
fixed four paths, the courtyard's first-frame mean absolute RGB error was
6.27. With the extra paths it fell to **4.70**. The previous build scored
6.31. In the dark aisle the same three numbers were 2.56, **2.09** and
2.67. Our control traces 128 paths per receiving pixel with the same
geometry and exposure. It shares the renderer's approximations.

The [previous reading of Rasmus Rønn Nielsen's Unity talk](m86-stability.md#what-was-missing)
left two ideas open. We tested our own bounded versions of both.

- **Neighbors.** The [gather shader](../../Packages/NGIN.Renderer.Terrain/shaders/CacheGather.cs.hlsl)
  keeps the center and rotates eight surrounding taps per pixel. The
  pattern stays fixed across frames. Widening the search on every new
  patch softened even high-sample stills. We now narrow it as the patch
  accumulates its first 20 paths. Neighboring surfaces still have to agree
  in plane and normal.
- **Hits outside the camera.** A first diffuse hit can contribute a sample
  to a [second table](../../Packages/NGIN.Renderer.Terrain/shaders/CacheHits.cs.hlsl)
  even if no pixel sees it. We store the incoming light from the rest of
  a fresh path. The [path shader](../../Packages/NGIN.Renderer.Terrain/shaders/Bounce.hlsli)
  evaluates the hit's direct light and reflectance again on lookup. Feeding
  filtered light back into the table would count old energy repeatedly.
  The table accepts one candidate per active receiver, checks geometry,
  limits accumulation to 16 updates and expires hits after 24 idle frames.
  A turn of the sun or a change of ray region clears secondary history.

| One change to the revised player | Courtyard change | Aisle change | RGB error after 65° turn |
| --- | ---: | ---: | ---: |
| Default | 0.161 | 0.068 | 1.489 |
| Fixed four paths, `--rays 4` | 0.174 | 0.072 | 1.497 |
| Regular neighbors, `--gather grid` | 0.166 | 0.071 | 1.501 |
| No secondary reuse, `--bounce-cache off` | 0.164 | 0.076 | 1.496 |

The smaller table mostly helped stability in the dark aisle. Average
settled RGB error there was almost identical with reuse enabled and
disabled, 1.630 and 1.629. We still trace the paths. This is a variance
experiment with a memory cost of 9.25 MiB at 131,072 primary slots,
including candidates and winner indices. The control bypasses reuse but
retains these allocations. A primary patch can survive 12 hidden frames
if there is room in its bucket. On return its history weight is capped.

## A switch exposed a test error

| Last frame with lamps | First frame without lamps |
| --- | --- |
| ![Warm lantern light on the chapel columns](m86/lanterns-on.png) | ![Daylight remains after the switch](m86/lanterns-off.png) |

*Frames 8 and 9 of the chapel sequence. Look at the wall below each
lantern. The shaft across the aisle remains. [Stone and timber sources](../../Examples/Engine.Meadow/content/chapel-NOTICE.txt).*

The first test failed on both APIs. The hidden still that populates
streamed geometry had also seeded the first visible frame with 32 paths.
The switch restarted the cache without that advantage. The two dark
images differed by 3.05 RGB levels on average. We isolated stills from
the live sample counter and reset landscape reconstruction on lighting
changes. The first eight dark frames now match a fresh dark launch byte
for byte in the chapel and Sponza on both APIs. This is a fixed-clock
test. It cannot establish the absence of trails under moving lights.

## Sky between leaves

| Previous turn | Revised turn |
| --- | --- |
| ![Bright holes between leaves on the trail](m86/turn-before.png) | ![Reprojected sky behind the canopy](m86/turn-after.png) |

*Same frame 46 of a 12° turn. Inspect the holes against the sky and the
thin branches. Some moving edges are softer. The comparison below shows
what the stills cannot.*

[Watch all 320 frame pairs](m86/refinements.mp4). Previous on the left,
revised on the right. Every four seconds the shot changes from the
courtyard to a 65° turn from the aisle, the gallery switch, the fixed
trail and the 12° canopy turn. The gallery goes very dark at ten seconds.
Each side uses 640 × 360 pixels with 12 pixels of padding above and below.
Playback is slowed to 16 fps. H.264 can obscure fine noise.

Sky had no usable motion vector. We now project its direction into the
previous camera, ignoring translation. The [temporal pass](../../Packages/NGIN.Renderer.Terrain/shaders/Reconstruct.ps.hlsl)
interpolates color but checks a real depth sample. Blending leaf and sky
depth had created positions belonging to neither surface.

| Sequence | Mean change before | Mean change after |
| --- | ---: | ---: |
| Sponza courtyard | 0.194 | 0.161 |
| Dark aisle | 0.089 | 0.068 |
| Chapel | 0.583 | 0.443 |
| Fixed trail | 2.533 | 2.153 |
| Trail turn | 9.779 | 7.809 |
| Forest slide | 3.496 | 2.608 |

The two moving shots include real motion. Blur can lower these numbers.
As a separate check, mean RGB error against the still reference for the
fixed trail over frames 33–64 fell from 4.99 to 4.42. At the end of the
60 cm forest slide it fell from 9.18 to 8.97. These comparisons include
jitter, thin coverage and streaming differences. A 24° sun sweep in Sponza
ended at 3.76 versus 3.77 before. There is little evidence of a change in
gradual relighting accuracy.

## Cost and reproducibility

Windows 11 x64, Core i7-13700KF, RTX 4080 driver 617.42, clang-cl Release,
D3D12 hardware queries, two segments, 131,072 slots. The earlier renderer
is `3cdc2a3`, also used by `6edc318` with the sequence controls from
`67f51cf` for the new moving shots. The final player is `22e88f5`.
The [measurement record](../plans/measurements/m86-refinements-win-4080.json)
identifies each run, raw file in `build/rim`, archive and original capture
by hash. The old streamed runs include the still seed described above.

One 64-frame run per pose and setting, fixed clock. Mean change averages
the absolute per-pixel difference of 0.2126 R + 0.7152 G + 0.0722 B over
the 31 consecutive pairs in frames 33–64. Both metrics use the original
8-bit PPM streams. For turns and sun motion we compare the last frame
with the matching endpoint reference.

| Native 2560 × 1440 | Previous p95 | Final p95 |
| --- | ---: | ---: |
| Sponza arcade | 4.09 ms | 4.09 ms |
| Sponza emission | 3.93 ms | 4.32 ms |
| Chapel | 13.55 ms | 13.34 ms |
| Trail | 10.89 ms | 9.72 ms |
| Forest flight | 14.97 ms | 14.94 ms |

One unpaced run per view after eight warm-up intervals, 240 frames each
or 2,000 for the flight. Eight flight intervals exceeded 16.67 ms and
the longest was 23.12 ms. An earlier run before the still correction
measured 15.31 ms at p95 with nine over budget. Treat small differences
as run-to-run variation. The flight remains under the p95 target on
this GPU. Individual frames can still miss 60 Hz.

The [lighting suite](../../Examples/Engine.Meadow/tests/Lighting.py) and
[Basin editor checks](../../Tools/NGIN.Editor/tests/Basin.py) passed on
D3D12 and Vulkan. Forced compute also rendered eight live two-segment
frames on each API on this same RTX card. Vulkan validation ran with
the interfering `VK_LAYER_OWE_EXTMEM` layer disabled for the test process.
We have no timing for a compute-only device.

For a live review, press **L** in the emission gallery, then hold **J**
or **K** in the arcade. Turn under the leaves on the trail. Can we retain
the new stability at those edges while recovering more of the fine detail
during motion?

[Next experiment · Light in the shadows](m863b.md)

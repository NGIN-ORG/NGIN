# Proposed M8.11 · Stable indirect light in dark rooms

29 December 2026 · Research and Windows measurements · [M8.10 hybrid trial](../journal/m810-hybrid.md) · [Roadmap](ngin-engine-forest.md)

**30 December update.** Renderer work pauses after the
[canopy study](../journal/m8115.md). [M9.0](m90/README.md) reviews world
authoring with the existing defaults. The provider decision at the end
of this plan remains open.

**Decision proposed for review.** Keep surface GI as the Sponza default. Start
work on cascaded irradiance fields and reopen the 3D Radiance Cascades
experiment. Give them the same scenes, ray interface, comparison tools and
cost limits. No change to M9, the shipped presets or the editor is implied
by this proposal.

## What the camera shows

The hybrid made the GI more repeatable. It also replaced some moving noise
with stationary islands of light and dark. Our previous acceptance check
rewarded temporal stability and counted extreme bright pixels. Neither
measurement catches broad dim patches very well.

| Surface cache | Dense hybrid at 0.35 |
| --- | --- |
| [![Shadowed side aisle](../journal/m810-hybrid/aisle-surface.png)](../journal/m810-hybrid/aisle-surface.png) | [![Same aisle, stronger bands on the floor](../journal/m810-hybrid/aisle-hybrid.png)](../journal/m810-hybrid/aisle-hybrid.png) |
| [![Arcade with surface lighting](../journal/m810-hybrid/arcade-surface.png)](../journal/m810-hybrid/arcade-surface.png) | [![Arcade with hybrid lighting](../journal/m810-hybrid/arcade-hybrid.png)](../journal/m810-hybrid/arcade-hybrid.png) |

*Daylight, fixed exposure, no added lights. Existing captures of Crytek
Sponza by Frank Meinl, Crytek, via Morgan McGuire.
[CC BY 3.0 and adaptations](../../Examples/Engine.Meadow/content/sponza-NOTICE.txt).*

### Measuring the patches

I measured the spread of **local brightness errors** across each dark
region. A uniform change of exposure or mean brightness can hide a problem
in a simple average. An image with alternating bright and dark errors still
scores poorly here. Smaller values are better. Units are 8-bit display
luma levels. The last two columns are additional D3D12 captures.

| Region | Surface | Dense probes | Hybrid 0.35 | Hybrid 0.35 + GTAO | Hybrid 0.80 |
| --- | ---: | ---: | ---: | ---: | ---: |
| Atrium curtain | 0.328 | 0.977 | 0.684 | 0.666 | 0.405 |
| Side aisle | 0.495 | 3.033 | 1.284 | 1.273 | 0.609 |
| Arcade | 0.984 | 3.368 | 1.880 | 1.887 | 1.015 |
| Gallery | 0.865 | 3.951 | 1.815 | 1.817 | 1.002 |

The 0.35 hybrid had 1.91–2.59 times the surface error spread. The effect
persisted with 8 × 8 and 32 × 32 windows. The dense hybrid's change from
surface tracked the dense probe-only change closely across the same
windows (correlations 0.90–0.99). This implicates the field contribution.
The images alone cannot separate visibility errors from insufficient
directional samples or badly located probes.

| Region | Surface return error | Hybrid 0.35 | Hybrid 0.80 | High surface |
| --- | ---: | ---: | ---: | ---: |
| Atrium curtain | 0.286 | 0.165 | 0.245 | 0.319 |
| Side aisle | 0.388 | 0.189 | 0.328 | 0.384 |
| Arcade | 1.180 | 0.557 | 0.968 | 1.274 |
| Gallery | 0.467 | 0.261 | 0.398 | 0.397 |

At 0.80, return differences fell 14–18% relative to surface. The arcade
had 31 bright outliers versus 37 on surface and 28 at 0.35. Raising the
surface profile to high alone gave mixed motion results. Raising dense
probes from 64 to 256 rays helped the gallery considerably, but the
arcade spread remained 1.401 and the aisle 0.810. The extra rays also made
an animated sun expensive.

Try the existing local review build from the repository root.

```powershell
& '.\build\hybrid\Review\01 - Sponza daylight.cmd' --hybrid-detail 0.8
& '.\build\hybrid\Review\03 - Dark aisle.cmd' --hybrid-detail 0.8
```

Press **P** for surface, **P** again for probes and **H** for the selected
hybrid. Wait for the cache to settle after switching. The two hybrid
settings run the same passes. The weight change offers a useful comparison
while the field is being repaired.

### Reproduction

Use the [recorded flags, crops and hashes](measurements/m810-hybrid-win-4080.json)
and [Hybrid.py](../../Examples/Engine.Meadow/tests/Hybrid.py). Windows,
RTX 4080, D3D12 inline queries, 960 × 540, fixed clock. Each new surface
control matched the original 48-frame stationary and 65-frame motion
streams by SHA-256. Extra trials appended `--gtao on` to surface and dense,
`--hybrid-detail 0.8` to dense, and `--gi-profile high` to surface and the
0.80 variant. The GTAO checks used stationary captures. All new measurements
here are image comparisons. The desktop was busy during timing collection.

1. Use the same integer luma conversion as Hybrid.py. For frame 48, direct
   and reference, evaluate the mean in every 16 × 16 window wholly inside
   the corresponding crop, stepping one pixel at a time.
2. Keep windows with mean reference below 40 and mean direct below 35.
   For each method subtract the reference mean at the same window. Report
   population standard deviation of these signed differences. Also retain
   the mean bias, since the spread alone cannot detect uniform darkness.
   For instance the arcade mean error changed from +0.17 to −1.34 at 0.35
   and −0.31 at 0.80.
3. Use the unchanged 35 cm out-and-back motion test. Compare frame
   indices 12 through 29 against 64 minus the index. Report mean absolute
   luma difference. Equal-pose comparisons isolate repeatability, while
   a moving-camera review is still needed for trails and disocclusions.

The [128-path reference](../../Packages/NGIN.Renderer.Terrain/shaders/Reference.ray.cs.hlsl)
shares NGIN's ray geometry and illumination evaluator. It has sampling
noise, and cannot reveal errors common to both inputs. These are comparative
diagnostics. Add a converged, independently checked linear-HDR reference
before claiming physical accuracy.

## What the shaders actually do

1. **The resolve has no measure of probe reliability.** The
   [receiver](../../Packages/NGIN.Renderer.Terrain/shaders/CacheCompose.ps.hlsl#L255)
   supplies the weight of compatible surface taps. It measures spatial
   support, not convergence. The [blend](../../Packages/NGIN.Renderer.Terrain/shaders/Hybrid.hlsli)
   gives probes at least 65% of the final mix at the trial setting, even
   when their own support is poor. Its luminance ceiling limits excess
   brightness. Dark probe failures pass through. Keeping the surface
   history separate and mixing before albedo are both sound.
2. **Poor support can turn into darkness.** The
   [lookup](../../Packages/NGIN.Renderer.Lighting/shaders/ProbeLookup.hlsli)
   divides by the larger of 0.03 and total weight. With identical nonzero
   probe values and weight 0.006, the result is 20% of the expected value.
   A zero-weight query is indistinguishable to the caller from real black.
   A blind change to the denominator could amplify a single bad probe.
   Return validity and weight explicitly and choose a fallback first.
3. **Light and distance have different bandwidth requirements.** The
   [integrator](../../Packages/NGIN.Renderer.Lighting/shaders/ProbeIntegrate.hlsli)
   projects both into six wide cosine lobes. A single lobe can see a nearby
   pillar and a distant opening. The moments lose the edge. Sponza has no
   equivalent to the [workshop's analytic partition test](../../Packages/NGIN.Renderer.Interior/shaders/Partition.hlsli).
   Probe interpolation also uses the material normal to offset the receiver
   and reject probes. Test the geometric normal for visibility and reserve
   the shading normal for evaluating light.
4. **The sampling error stays fixed.** The field uses the same primary
   direction set, deterministic [secondary seeds](../../Packages/NGIN.Renderer.Terrain/shaders/ProbeField.cs.hlsl)
   and a coarse backface confidence. There is no probe relocation or
   progressive refinement at rest. The [field setup](../../Packages/NGIN.Renderer.Terrain/src/SurfaceCache.inl#L111)
   gives approximately 58 × 49 × 48 cm spacing even in dense Sponza,
   compared with 8–16 cm architectural surface cells. A changed sun can
   refresh all 98,304 probes in one frame.
5. **Our reference has blind spots.** The [ray scene](../../Packages/NGIN.Renderer.Terrain/src/Radiance.cpp#L88)
   skips the three [masked material groups](../../Examples/Engine.Meadow/tools/SponzaCook.cpp#L149)
   and approximates reflectance per triangle. The staged Sponza asset
   contains 34,940 masked triangles out of 262,267. Verify coverage on
   chains and foliage before evaluating thin-geometry techniques. This
   omission alone does not explain the broad errors on stone.

## What to take from the research

YouTube listed English automatic captions for both links but returned empty
caption bodies. I used the full published chapter list and bibliography
for [MARKitekta's Lumen overview](https://www.youtube.com/watch?v=v8_JmK906fw)
and the description and implementation for [Vladimir Kosachev's Solis demo](https://www.youtube.com/watch?v=H1tSas4XYVI).
No spoken quotations or frame-specific claims are inferred.

- **Lumen.** Directional radiance, octahedral encoding, DDGI, screen probes,
  world probes and the surface cache serve different purposes. Epic caches
  material and lighting at ray hits and filters incoming directions before
  evaluating the receiving material. It treats near and distant lighting
  separately. Our surface patches already estimate light at receivers.
  Relabelling them would miss the architectural difference.
  [Epic's final gather](https://www.unrealengine.com/tech-blog/unreal-engine-5-goes-all-in-on-dynamic-global-illumination-with-lumen?lang=en) ·
  [Epic's surface cache and screen traces](https://dev.epicgames.com/documentation/en-us/unreal-engine/lumen-technical-details-in-unreal-engine) ·
  [AMD's two-level design](https://gpuopen.com/download/GPUOpen2022_GI1_0.pdf)
- **Solis.** Its [DDGI scheduler](https://github.com/VrKosachev/Solis/blob/999354130277881cde43cc0541460dd4c1681834/Engine/src/Renderers/DDGIRenderer.cpp#L134-L165)
  divides a probe budget between four grids. The inspected revision centers
  the grids on a configured origin. Its [probe lookup](https://github.com/VrKosachev/Solis/blob/999354130277881cde43cc0541460dd4c1681834/Engine/shaders/ddgi/ddgi_common.hlsl)
  separates directional distance and irradiance resolution and uses probe
  state and relocation. Take these ideas independently of its deferred
  renderer, many-light sampling, denoiser and upscaler.
  [Production DDGI](https://jcgt.org/published/0010/02/01/) ·
  [RTXGI relocation and classification](https://github.com/NVIDIAGameWorks/RTXGI-DDGI/blob/main/docs/DDGIVolume.md)
- **GTAO and SSILVB.** NGIN's optional [contact occlusion](../../Packages/NGIN.Renderer.Lighting/shaders/InteriorOcclusion.hlsli)
  already uses four horizon slices, a 22 cm limit and an 8–14 m fade.
  Its job is contact detail. XeGTAO is a useful depth-pyramid and spatial
  filter comparison. Visibility bitmasks preserve gaps behind thin objects
  by representing angular sectors. Single-layer depth still lacks hidden
  or offscreen geometry. Test the visibility part first. Only try local
  colour bounce once the near and far contributions can be separated.
  [XeGTAO](https://github.com/GameTechDev/XeGTAO) ·
  [Therrien, Levesque and Gilet](https://arxiv.org/html/2301.11376v1)
- **Two meanings of cascades.** Cascaded DDGI changes probe spacing across
  the world. Radiance Cascades divides light paths by distance and varies
  angular resolution with interval distance. The latter requires directional
  light and visibility until intervals are merged. A six-lobe irradiance
  texture cannot recover that information. For 3D, test sparse world-space
  intervals and visible-surface ray splitting.
  [Split Radiance Cascades](https://arxiv.org/abs/2607.20384v2) ·
  [Chandra reference implementation](https://github.com/entropylost/chandra)

## One 3D pipeline with selectable lighting

Keep the current forward path with optional clustered local lights and a
separate GI resolve. The [two scene loops](../journal/m810.md#what-moved-into-the-engine)
still own different materials, world streaming and dynamic geometry.
Keep those adapters. Move common GI work into [NGIN.Renderer.Lighting](../../Packages/NGIN.Renderer.Lighting/README.md)
as a second scene consumes it. Use [NGIN.RenderGraph](../../Packages/NGIN.RenderGraph/README.md)
for transient pass dependencies and import persistent per-view histories.
Leave 2D and the independent reference path alone.

| Boundary | Responsibility |
| --- | --- |
| Scene adapter | Depth, geometric and material normals, diffuse response, direct diffuse and emission, motion validity, geometry and light revisions |
| Ray backend | Same hit data, mask semantics and units on inline queries and compute BVH. Include a capability report for each view. |
| Indirect provider | Surface, DDGI, experimental hybrid or Split RC. Return incident diffuse irradiance divided by π, confidence, validity, age and diagnostics. Keep directional caches private to a provider. |
| Contact and resolve | Choose one contact policy. Combine indirect once, apply albedo once and preserve direct light, emission and specular. Post processing follows HDR composition. |
| Editor and player | Discover supported modes through the same command descriptors. Expose one preset and an advanced panel, including timings and history reset. Preserve earlier scene defaults. |

Only investigate a deferred opaque path if profiling identifies repeated
material shading, overdraw or many-light evaluation as the limiting cost.
Switching rasterization architectures cannot restore lost probe visibility.

## Proposed sequence and decision points

**8.11.1 — Diagnose and correct the existing field.** Add individual views
for probe-only and patch-only light, total weight, strongest probe, weighted
distance rejection, backfaces, validity, age, clamp activity and final mix.
Run a constant-light box, a thin divider with a movable door, curtains and
the four daylight crops. In a diagnostic pass trace receiver-to-probe
segments to identify false acceptance and false rejection. Test geometric
normal bias, support-aware fallback and invalid-probe handling independently.
Track real blacks in a sealed room. Remove the hard ceiling only if measured
leakage stays controlled.

**8.11.2 — Build the first irradiance cascades.** First compare six-lobe
lighting with a separate directional distance atlas on one fixed grid.
Test relocation, classification and progressive sampling with a stable ray
subset for geometry. Add two overlapping levels with approximately 0.25 m
and 0.5 m spacing in a test room. Compare a static grid with world-aligned
scrolling near the camera. Blend only valid levels, invalidate recycled
cells and fall back to a coarser level at a cut. Prioritize newly visible,
changed and uncertain probes while limiting stale age. Log actual trace
time, memory, queue depth and recovery after toggling lights.

Start with two 24 × 16 × 24 grids, 18,432 probes total. At 1,024 probe
updates and 64 paths each, a uniform sweep takes 18 frames. A priority
queue and rapid lighting response are essential. An 8 × 8 RG16F distance
tile costs 4.5 MiB across those probes before padding or history. Test the
angular sampling budget explicitly. Sixty-four rays give little support
per tile texel in a single update. Keep the existing dense field as a
comparison only.

**8.11.3 — Reopen Radiance Cascades.** Prototype a separate 3D Split RC
provider in the same room and daylight arcade. Start with one diffuse
bounce, three distance intervals, sparse world cells and deterministic
sampling. Validate interval coverage, transmittance and near blockers
against direct ray integration before adding history. Compare equal ray
counts and equal GPU time. Report hash occupancy, overflow, bandwidth and
per-level cost. Only add a second bounce and a chapel test if it beats a
meaningful quality or cost point. Keep DDGI independently selectable.

**8.11.4 — Compare contact detail and a different final gather.** Freeze
the world-lighting winner. Compare contact off, current GTAO, spatially
filtered GTAO and 32-sector SSILVB on the same fixtures, including masking,
screen edges and camera turns. For a directional experiment, trace short
rays from adaptive visible-surface probes, shade hits once and query the
far directional cache only for unblocked directions. For an irradiance-only
fallback, preserve the validated diffuse estimate. Avoid adding two complete
bounce estimates, stacking AO or relying on full-frame TAA to disguise noise.

**8.11.4a — Track close walls during movement.** The
[wall study](../journal/m8114a.md) covers continuous DDGI blending,
selective extra sampling, close masonry reconstruction and overlapping
surface histories. Repeat the matched camera paths before changing the
default provider or the live ray budget.

**8.11.5 — Stabilize close foliage.** The [Alder Basin study](../journal/m8115.md)
tracks the sky-to-ground colour change during vertical motion (a), isolates
the second pattern in direct shadows (b) and compares both providers and
Windows traversal paths in the same scene (c). Provider defaults stay unchanged.

**Provider decision still pending.** Keep experimental choices off by default
until daylight Sponza, the moving chapel door, After Hours' partition and
bin, and an Alder Basin transition pass on both Windows APIs. Verify the
compute path separately. Keep camera cuts, rapid turns and stationary
twilight scenes in the review. Save matched clips, timings and images.

### Suggested acceptance criteria

- At least 30% less equal-pose return error than current surface in each
  daylight crop. Keep 16-pixel error spread within 10% of surface in each
  crop, with no increase in bright outliers or new visible dark bands.
  Check mean bias and the 8- and 32-pixel results as well.
- During changes, aim for 90% of the final visible lighting change in
  eight frames. Reject stale bright trails, scrolling seams and light
  showing through a closed partition. Measure both increases and decreases.
- Reuse the earlier [2.5 ms median GI target at 1440p](../journal/m863b.md)
  on the RTX 4080 and aim for ≤32 MiB extra persistent memory. Report p95
  and worst frames separately, including changes to sun and geometry.
  Repeat on a quiet machine before making a performance decision.
- The [previous trial](../journal/m810-hybrid.md) measured 1.105 → 1.294 ms
  D3D12 and 1.071 → 1.338 ms Vulkan for fixed 900p surface → dense hybrid.
  In a separate 540p moving-sun test, dense hybrid reached 2.668 and
  2.892 ms, or 9.073 and 7.722 ms at 256 rays. These workloads have
  different resolutions. None establishes a 1440p result.

If a candidate misses those goals, retain the existing default and record
which dimension failed. A stable but visibly incorrect shadow is a failure.

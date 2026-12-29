# Rendering research for a realistic landscape

Decision notes for the [engine roadmap](ngin-engine-forest.md). These are
proposed experiments. The [Windows review](measurements/m5-review.md) is the
measured baseline for Briar only.

**First investment.** Build a convincing 32 m meadow edge and a continuous
ground-to-ridge flight. Spend the first rendering budget on calibrated
materials, detailed plants, moving shadows, atmosphere and continuity of
shape and light across distance. Keep a portable raster path playable while
measuring more expensive techniques with the same content.

## What the camera must see

Use the supplied Chlorophyll frames as composition references. Create original
terrain, planting and weather. Keep reference photos, measured scale, asset
rights, a neutral-light turntable and an approved moving shot for each biome.
A screenshot can establish a composition. It cannot establish motion quality,
scale or throughput.

| Review shot | Direction | Failure to look for |
| --- | --- | --- |
| Meadow edge | Eye height among blades, broad leaves, seed heads and sparse yellow flowers. A dark, varied hardwood edge gives way to green breaks and rolling ridges. Leave much of the frame to a blue sky with sunlit cumulus. | Repeating tufts, neon grass, ground visible between clumps, opaque leaf cards, flat sky or a uniform dark band of trees |
| Ravine overlook | Keep the near slope open. Frame the right side with a mature asymmetric crown. Layer a shaded stratified rock wall, narrow river, irregular treeline and increasingly pale ridges. | Stretched cliff textures, flat cutouts, a fog wall, rock without contact shadows, every gap filled with props |
| Under the crown | Walk from deep shade into backlight past a trunk, litter, exposed roots and a fallen branch. Pause and turn back into the shadows. | Waxy highlights, black undersides, green light bleeding through rock, exposure pumping, sliding shadows |
| Unbroken ascent and return | Leave the flowers, skim the crown, cross tiles, climb over the ravine, reverse rapidly and land at a second unprepared spot. Repeat with low sun and a gust. | Density rings, shrinking crowns, popping shadows, history trails, streaming holes or hidden cuts |
| Harbor at dusk | Contrast the landscape with a wet quay, warm workshop, moving lamp and cool sky reflected in the water. Open and close the door while crossing the threshold. | Glowing corners, vanishing reflections, lagging light, glass halos or a crushed interior |

Lock cameras, weather, field of view, output transform and exposure for the
technical comparison. Record a separate eye-adaptation run. Review at normal
speed and step through transitions. Visit seeded off-route cells in every
biome and distance band, including empty and dense extremes. Hold out some
camera paths until review. Require side-by-side approval of stills and clips
before replacing goldens.

## Get the source assets right

The [M5.1 oak and hazel trial](../journal/m51-trees/README.md) preserved
the triangle counts, yet the Blender round trip changed packed wind values
on 150,462 of 308,124 leaf vertices. The float control preserved every value.
Retain this test when evaluating importers and runtime packing.

1. **Calibrate.** Keep metres, [camera-relative coordinates](../guides/engine-coordinates.md),
   a grey card, roughness ramp, neutral sphere and known sun direction. Check
   linear HDR energy and final display output separately. Calibrate albedo and
   roughness without baked sun shadows. Start with fixed exposure and one
   documented tone curve.
2. **Trial two trees.** Generate a seeded mature broadleaf and a smaller
   understory tree in [ProcThreeTree](https://github.com/SamG-Coder/ProcThreeTree).
   Compare an artist-adjusted Blender version under identical lighting. Inspect
   crotches, taper, branching order, crown gaps, branch sag, normals and
   underside views. Reject species that only work from a distant camera.
   The project advertises GLB, LODs, rigs, wind and collision. Verify each
   exported attribute independently before relying on it. Track source revision,
   recipe, seed, tools, textures, redistribution terms and notices. Follow
   the project's [licence notes](https://github.com/SamG-Coder/ProcThreeTree/blob/main/README.md)
   for generated and imported content separately.
3. **Prove interchange.** Try [Blender glTF export](https://docs.blender.org/manual/en/5.1/addons/import_export/scene_gltf2.html)
   as an offline interchange step. Validate axis, scale, triangulation, UV seams,
   vertex splits, tangents, leaf pivots and masks against the DCC viewport.
   Convert [glTF material inputs](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#materials)
   once into the [linear NGIN material convention](../guides/ngin-assets.md#author-a-material).
   Decode base color RGB from sRGB, preserve linear alpha and data maps,
   and validate the channels used for occlusion, roughness and metalness.
   Report every unsupported extension or lost wind channel. Today the mesh
   source fixture stores XYZ and UV. Prototype richer data in the host cooker
   and review versioning and migration before changing the pack. Keep DCC
   tools, import libraries and external services out of the player.
4. **Build a small, complete kit.** Include several growth stages, damage and
   deadwood, leaf clusters, grass, forbs, ferns, moss, wet and dry soil, loose
   stones and rock strata. Mix licensed scans with authored forms where the
   rights permit redistribution. Expose variation by age, moisture, aspect and
   shelter. Blend terrain and meshes across roots, cliff bases and stream banks.
   Put a simple redistributable test asset through the same deterministic cook.

## Geometry, wind and shadows

The [Chlorophyll developer's 10M-tree test](https://www.youtube.com/watch?v=VC_NUxbeA0E)
describes evicting individual GPU instances and traversing an aggregate voxel
tile at small screen footprints. Unique tiles still cost memory and storage.
[Epic's foliage documentation](https://dev.epicgames.com/documentation/en-us/unreal-engine/nanite-foliage)
combines reusable parts, skinning and a transition to aggregate voxels.
[Bruneton and Neyret](https://onlinelibrary.wiley.com/doi/full/10.1111/j.1467-8659.2012.03016.x)
treat lighting between and within crowns as a problem across scales. Test
these ideas independently. Preserve a simple indexed path for comparison.

| Scale | First implementation | Competing experiment |
| --- | --- | --- |
| Nearby | Indexed trunk and branch clusters, geometric blades and leaf clusters, two-sided transmission, contact and self-shadow | Reuse branch parts, compare fully modeled leaves with tight masked clusters at equal coverage. Measure shaded pixels, triangles, upload cost and memory. |
| Stand | Group crowns by projected error, preserve gaps and average opacity, reduce wind to branch motion | Compare simplified geometry with depth-aware multi-view impostors. Sweep around silhouettes, including top views and low sun. |
| Ridge | Stream a coarse, lit parent representation per tile with conservative bounds and occupancy | Compare clustered crowns, impostor groups and sparse directional voxel proxies made from the same trees. Test parallax, holes, shading, disk cost and build time. |
| Horizon | Use terrain, coarsest canopy, sky visibility, aerial perspective and cloud shadows | Test a canopy-density hierarchy for directional extinction and low-frequency indirect light. Validate energy and color against traced references. |

Use an error threshold in projected pixels per view, hysteresis, stable
sampling and a bounded overlap interval. Parent data remains available until
all required children are ready. Share stable identities, phase and wind
across representations. Handle transitions once for motion, silhouettes,
depth, picking and shadows. Reproject with previous deformed positions and
previous camera origin. Reject invalid history after cuts, disocclusion,
edits and page changes. Avoid double opacity and duplicate shadow casters.
Draw a per-pixel view of selected level, error, history weight and missing
pages. Test both sides of each threshold with a very slow dolly and a fast
reversal. Record crown coverage, silhouette error, luminance jump and temporal
error against an all-detail crop. Freeze tolerances from repeated captures
before comparing alternatives.

Treat [leaf reflection and transmission](https://graphics.cs.yale.edu/publications/real-time-rendering-plant-leaves)
separately. Preserve coverage during mip filtering, vary roughness and normals,
and use branch stiffness and shared gusts to avoid synchronized motion.
Start with stabilized sun cascades, localized contact detail and a coarse
distant canopy shadow. Compare cached or virtual shadow pages only after
measuring the footprint of moving vegetation. [Epic documents page invalidation
from deformation](https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine).
Measure invalidated pages, caster work, leaks, swimming and contact loss with
wind on and off. Drop the cache if invalidation costs more than redrawing.

## Sky, weather and water

- Use [Hillaire's atmosphere work](https://onlinelibrary.wiley.com/doi/full/10.1111/cgf.14050)
  to prototype transmittance, multiple scattering, sky view and distance-based
  aerial perspective. Couple direct sun, sky irradiance, surface and volume
  lighting to one weather state. Check horizon gradients and distant contrast
  at noon, sunset and above a valley inversion.
- Start with a weather map, altitude profiles, density erosion, directional
  scattering, early exit and temporally reconstructed cloud ray marching.
  Keep a cheap sky for lower budgets. Compare a ground-view layer with local
  volumes for flight using [Guerrilla's Nubis work](https://www.guerrilla-games.com/read/nubis-cubed).
  Compare [cloud shadow maps and secondary marching](https://dev.epicgames.com/documentation/en-us/unreal-engine/volumetric-cloud-component-in-unreal-engine)
  on the same sunlit slopes. Wind must move the ground shadow with the cloud.
- Integrate height fog and local mist in a coarse camera-aligned 3D grid.
  Test shafts, river spray, transparent leaves, sky and wet surfaces in one
  composition. Follow [Smolder's integration questions](https://advances.realtimerendering.com/s2026/index.html)
  about transparency and shared light. Resolve transmittance once per segment
  to avoid applying extinction twice. Track history ghosting at cliff edges.
- Give water a continuous bed, depth-dependent absorption, shallow scattering,
  directional flow, contact foam and reflections with an off-screen fallback.
  Preserve shoreline shape and flow across tile boundaries. Use a single
  depth and exposure convention for water, mist and reflections.

## Scale without a visible streaming radius

Start with a fixed seed and hierarchical tiles. Reuse shared source meshes,
material tables and reusable plant parts. Keep instance records compact and
stream geometry, texture mips, collision, lighting and proxies on independent
budgets. Prefer coarse guaranteed coverage, then pages by screen error,
motion, predicted arrival and gameplay urgency. Allow separate viewpoints
for the player, editor and shadows. Bound decompression, upload, retired pages
and pending requests. Measure a cold teleport alongside predicted traversal.
Never require a scripted preload to hide a normal streaming boundary.

The reported **10 million trees over 15 km²** translates to about 6,667 stems
per hectare, or 1.22 m spacing on a uniform square grid before allowing for
meadows and cliffs. Use a 3 km × 5 km synthetic load test. A mature forest
needs its own density distribution. Report total logical trees, saplings and
ground cover separately. Publish loaded cell counts, resident instance bytes,
individual GPU instances, selected proxies, submitted geometry, visible
crowns, covered pixels and overdraw. Keep proxy coverage separate from the
count of individually drawn trees.

Scale the authored landscape from 32 × 32 m to 256 × 256 m, then 1 km² and
finally a proposed 15 km². Give it its own species mix, age distribution
and open areas. At each step compare costs
at fixed viewport, density and speed. Hold the visible scene constant while
increasing world extent to expose global scans and unbounded allocation.
Then increase local density, species diversity and unique mesh count separately
to expose instancing assumptions. Stress city-like variety with distinct
rocks, bridge parts, buildings and material sets. A million copies of one mesh
cannot qualify the general geometry path.

## Which rendering research to fund

Start from [Graphics capabilities and limits](../guides/ngin-graphics.md#qualification-boundary)
and [M4.6 measurements](measurements/m46-review.md). Explicit image residency
and mip selection are useful today. [M8.6](../journal/m86.md) added optional
inline triangle queries, acceleration structure builds and refits on D3D12
and Vulkan. Hardware sparse residency and a production path tracer still
require separate capability checks, tests and budgets. Keep experimental
providers optional and give each one a removal condition.

| When | Evidence | NGIN decision and test |
| --- | --- | --- |
| First measured bandwidth bottleneck | [Real-time meshlet decompression](https://www.sciencedirect.com/science/article/pii/S0097849325001335) decodes compressed clusters in a mesh shader. | Compare offline packed data, compute expansion and native mesh decode. Include build time, crack checks, indexed fallback, upload bandwidth and GPU occupancy. Drop if memory saved fails to offset lost throughput. |
| Texture pressure persists after mip streaming | [Variable-rate texture compression](https://arxiv.org/abs/2510.08166) explores random-access JPEG sampling. | Compare conventional block-compressed mip pages first. Test new codecs on color only, measuring filtering, alpha edges, cache behavior and shader time. Preserve normal and mask accuracy. |
| Deferred until a scene exposes a limitation of surface GI | [DDGI](https://research.nvidia.com/publication/2019-05_dynamic-diffuse-global-illumination-ray-traced-irradiance-fields) and [Split Radiance Cascades](https://arxiv.org/abs/2607.20384) offer different spatial and angular sampling strategies. Split RC uses sparse world probes and apportions ray results by hit distance. | Compare with the [M8.6.3b baseline](../journal/m863b.md) on the same ray scenes. Keep the simpler solution unless the harder cases improve within budget. The paper's example time is specific to its scene and device. |
| Many moving local lights | [ReSTIR-sampled shadow maps](https://research.nvidia.com/labs/rtr/publication/zhang2025many-light/) select a subset for detailed shadows. | Try in the harbor at night after clustered lights and cached maps. Skip for a daylight scene dominated by one sun. |
| Ray count limits quality | [Variable Rate Ray Tracing](https://advances.realtimerendering.com/s2026/index.html) reallocates a frame's rays. [Adaptive sampling](https://balint.io/fssa/) couples sampling to reconstruction. | Compare uniform rays, a bounded scheduler and adaptive reconstruction at equal ray count and equal time. Measure disocclusions, fireflies, foliage and worst frames. A fixed ray count still allows variable traversal cost. |
| Animated acceleration structure updates dominate | [AMD tetrahedral cages](https://gpuopen.com/learn/ray-tracing-massive-amounts-animated-geometry/) map rays to shared rest geometry. The [research implementation](https://gpuopen.com/learn/amd-worldmotion-tetcageapi/) supplies examples. | Try static proxies, lower-rate updates and rigid branches before cages. Measure preprocessing, error against rasterized wind, seams, memory, traversal and update times. A geometry demonstration cannot establish full lighting or game performance. |
| Optional path-traced profile | [ReSTIR PT Enhanced](https://research.nvidia.com/labs/rtr/publication/lin2026restirptenhanced/) improves reuse. [Radiance Cascade Path Guiding](https://webpages.tuni.fi/vga/publications/RCPG.html) guides samples with material response. [ORCA](https://advances.realtimerendering.com/s2026/index.html) describes an intra-frame radiance cache. | Start with a converged offline reference. Test each change separately against a simple traced path. Compare variance, bias, temporal correlation, recovery after cuts, total frame time and memory. Keep offline if interactive targets fail. |
| Watch only | [GenSS](https://gpuopen.com/download/genss_generative_supersampling.pdf) studies generative reconstruction from sparse traced input. | Revisit when latency, reproducibility, geometry fidelity and motion are demonstrated. Exclude synthesis from image truth, picking and native performance claims. |

The [2025 production talks](https://advances.realtimerendering.com/s2025/)
on idTech 8 GI and ray tracing in Assassin's Creed Shadows are useful for
reviewing scene updates, thin geometry, foliage and dynamic lighting.
The [2026 course](https://advances.realtimerendering.com/s2026/index.html)
describes production approaches and prototypes. Treat talk claims, research
results and NGIN measurements as separate evidence.

### Lighting comparison

Use [the chapel, Sponza arcade and Alder Basin trail](../../Examples/Engine.Meadow/README.md#surface-cache-lighting)
as the indoor, mixed and outdoor controls. The chapel supplies a moving
occluder, switchable lanterns and an exterior in a streamed clearing. Keep
the original [harbor regression](../../Examples/Graphics.Harbor/README.md) intact.

1. Capture high-sample references at fixed camera poses and short moving
   sequences. Match camera, materials, lights, exposure and geometry. If the
   reference uses a DCC renderer, document any shading differences first.
2. Run ambient lighting and surface GI first. Compare candidate methods
   such as Split RC or DDGI on matched inputs. Compare equal ray budgets
   and equal elapsed GPU time. Vary only the indirect component. Track the
   linear diffuse contribution and final display output.
3. Report leakage through the closed door, contact loss, canopy color bleeding,
   stability after opening, time to recover from a cut and visible history
   trails. Include build, refit, tracing, resolve, filtering, denoising,
   cache warm-up, scratch space and peak resident bytes.
4. The initial reference allowance is **3 ms for indirect light and atmosphere
   combined**. Record a lighting-only improvement separately if the combined
   budget fails. Prefer a passing hybrid for the default profile. Move
   expensive improvements to an explicit higher tier. Require independent
   measurements on named AMD and NVIDIA devices before broad adoption.

### Distance fields and the unresolved term SPF

The request does not define SPF. Keep that term open. A related, concrete
experiment is a **signed distance field (SDF)** for static rock, terrain
transitions, broad contact shadows, collision queries and particle deflection.
[Epic's distance field notes](https://dev.epicgames.com/documentation/en-us/unreal-engine/mesh-distance-fields-in-unreal-engine)
describe thin-surface and deformation limitations. Compare a local sparse
field with depth, heightfield and triangle queries for missed contacts,
memory, cook time and updates. Preserve exact gameplay shapes where needed.
Use a density or transmittance field for porous foliage. Avoid assuming that
one scalar distance to a surface encodes the light passing through a crown.

## Promote only with evidence

Keep a small feature matrix. For each optional pass record capability,
dependencies, quality knobs, time, persistent and transient bytes, fallback
and a reason to enable it. Diff captures with each feature removed. Verify
that a disabled feature releases its resources and contributes no passes.
Compare indexed and native mesh paths, wind on and off, live and frozen
streaming, culling on and off and real motion against a stable camera.

For an Unreal comparison, build the same permitted scene, use matched camera
paths, sun, density, resolution, quality and hardware, and report engine
versions, settings, shader warm-up, CPU and GPU timelines, frame distributions
and memory. Do a second comparison at matched frame cost and judge anonymous
clips. Publish limitations, visual tradeoffs and lost features. A different
video, world population or vendor benchmark cannot establish superiority.

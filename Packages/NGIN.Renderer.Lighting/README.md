# NGIN.Renderer.Lighting

An optional clustered forward pass for local point and spot lights. The package
owns its grid, shadow atlas and caster geometry. Materials retain ownership of
ambient light, indirect light, environment reflections, emission and compositing.
Zero local lights contribute exactly zero.

For larger worlds, [stream a per-view working set](LightStream.md) from
64-bit world keys before calling `Prepare`. The optional CPU index reports
the number of visible candidates dropped and the work left unresolved.
Each active set still holds at most 512 lights.

## View configuration

[ProviderRegistry](include/NGIN/Renderer/Providers.hpp) is an opt-in list
of factories for opaque world-space triangles. The
[neutral client](../../Examples/Renderer.Providers/README.md) shows how
to install Terrain, Interior or an application factory, check a device and
request a compatible view. Products using a package's richer geometry
format can still construct its renderer directly.

[SelectIndirectProviders](include/NGIN/Renderer/IndirectProviders.hpp) maps the
available data to indirect methods. Receivers permit Surface GI. Architectural
receivers expose the patch controls and, with probes, Hybrid. A bounded
architectural volume also permits DDGI and Split RC. A triangle atlas
exposes its own batch and slice controls. `Provider::Resolve` checks
`ViewPipeline::surface` against that model before a view is created.

The [DDGI](include/NGIN/Renderer/Indirect/DDGI.hpp) and
[Split RC](include/NGIN/Renderer/Indirect/SplitRC.hpp) recorders take
[shared inputs](include/NGIN/Renderer/Indirect/CascadeInputs.hpp).
Provide the shader layout, a validated compute pipeline factory and an
arena that owns resources through the last submission. The host supplies
depth, normals, irradiance output, hit data and either ray queries or
software traversal, with the appropriate resource transitions. The
[Terrain adapter](../NGIN.Renderer.Terrain/src/SurfaceCache.inl) supplies
the current shader bundle. Other frame loops need matching bindings
and receiver data to enable these methods.

`ShadowPolicy::Coverage` is the default. The atlas reduces resolution as
pressure rises. `ShadowPolicy::Resolution` retains the requested face size
and prioritizes lights within the same 96 MiB. It reserves for the most
expensive possible selected mix of cubes and spotlights. Either policy
honours the caller's independent limit on the number of shadowed lights.

[ViewPipeline.hpp](include/NGIN/Renderer/ViewPipeline.hpp) defines the independent
choices for direct lighting, indirect transport, ray traversal, local
shadow quality and antialiasing. A default-constructed policy needs no
shadow atlas or ray geometry. Choose the supported features for a view
before creating resources. For example, a clustered view can rasterize
without a ray scene until diffuse GI or traced reflections are enabled.

```cpp
using namespace NGIN::Renderer;
ViewPipeline view{.indirect = IndirectMode::IrradianceProbes,
              .local = LocalMode::Clustered, .shadowBudget = 4};
const auto slots = view.ShadowSlots();
const auto inlineRays = view.NeedsRays() && UseRayQueries(view.traversal, device.Info().rayQueries);
```

Automatic traversal selects compute on a device without ray queries.
An explicit hardware request fails on that device. The render size helper
returns the internal image extent for one axis. Output and picking
coordinates stay in viewport pixels even with supersampling.

For diffuse bounce, see [surface patch placement and filtering](SurfacePatches.md).
The bounded-room layout and the streaming surface cache share receiver
tests. Each selects its own placement and refresh strategy.

## Recording

1. Link `NGIN::Renderer::Lighting` through the package's default library.
   Keep one `NGIN::Renderer::Lighting` instance per independently rendered view.
2. Call `SetGeometry` with one opaque, world-space triangle list. Put static
   vertices first, then a group that moves vertically, then a group that
   translates in XYZ. Pass the first **vertex** of each moving group as
   the second and third arguments. Each must start on a triangle boundary.
   Both groups are optional. Pass `~0u` for a missing group. Exclude
   non-casting glass, emissive sources and alpha cutouts. Supplying no
   triangles leaves every light active but unshadowed.
3. Before any surface or volume pass, call `Prepare` on a graphics recorder
   with the light span, camera, frame slot, shadow budget, vertical offset,
   optional brute-force mode and optional XYZ offset. The two world-space
   offsets are independent deltas from the uploaded positions. Each frame
   supplies the current values without reuploading the meshes. Rotation and
   scale changes require new geometry. Use unit camera axes with positive forward
   depth, the tangent of half the vertical field of view and width/height.
   Wait for the selected slot (0 through 2) before reusing its upload buffer.
   Record, submit and sample in order on the same graphics queue. The next
   `Prepare` overwrites the preceding grid.
4. Append `LightBindings::layout` to the receiving pipeline's binding layout.
   Bind `lights` to t9 and `atlas` to t10 as sampled textures. Include
   [Lighting.hlsli](shaders/Lighting.hlsli) from the material's fragment shader.

A material with exact room or portal boundaries can optionally define
`NGIN_LIGHT_PATH(receiver, source)` before the include. A false result
rejects this light on that segment for surfaces and volume samples, including
the exhaustive path. It does not affect cluster construction or shadow caching.

`LocalLighting` receives a world position, unit shading and geometric normals,
world-space eye position, linear base color, perceptual roughness and metallic.
It returns linear outgoing RGB for GGX with Lambert diffuse. `LocalIrradiance`
returns cosine-weighted incident light before the BRDF. `FogScattering` takes
a world position and a unit vector **toward** the eye. Its single-scatter
source includes the Henyey–Greenstein phase function with g = 0.22. Apply
medium density, extinction and step length in the integrator.

Intensity sets the scale of the inverse-square term. Finite source radius
softens its singularity and broadens highlights. The squared range window
and inner/outer spot half angles in degrees taper direct and volume light to
zero. The analytic light model supports fixed and contact-hardening shadow
filters.

A material with existing bindings at t9 or t10 can define
`NGIN_LIGHT_TABLE_REGISTER` and `NGIN_SHADOW_ATLAS_REGISTER` before
including the lighting shader. Change the corresponding host layout too.
Meadow binds these at t43 and t44 beyond its terrain textures.

## Limits and diagnostics

- The camera frustum has 16 × 9 tiles and 16 logarithmic depth slices, with
  the first covering the eye and the last open ended. CPU sphere tests are
  conservative for spot cones. No opaque depth is required for translucent
  or volume receivers. Offscreen samples evaluate every active light.
- Up to 512 scene lights are accepted. Invalid spans throw before recording.
  Each group of 64 active lights costs 36 KiB of masks. No per-cell truncation
  occurs. Brute-force mode bypasses the mask in the fragment shader.
- `Lighting::Prepare` and `ViewPipeline` default to a 512-light shadow
  budget. Set a smaller budget to trade coverage for resolution or zero
  to disable shadow maps. When demand exceeds the budget, active lights
  take priority. Their scores combine peak channel intensity with
  `range² / (range² + distance²)`. Lights entirely behind the eye get
  one eighth the weight. Residents get a 20% bonus to damp changes.
  Lower light IDs break ties. Excess requests still illuminate the scene
  and increment `unshadowed`.
- Each view uses one D32 atlas capped at 96 MiB. An empty atlas costs one
  texel. Spots through 60° half-angle need one face, wider spots and points
  need six. A 1024 or 2048 request packs up to 24 faces at 1024², or up to
  six at 2048² when requested. Larger layouts and the 512 request start at
  512² per cube face and 1024² per single-face spot. The base side shrinks
  in eight-texel increments to fit. A full 512-point view fits 3,072 faces
  at 88² each. A full 512-spot view with narrow cones fits 216² each.
- The layout reserves space for disabled requests up to the budget, counting
  cubes first. Circuit switches and input reordering preserve unrelated
  residents. `LightView::shadowResolution` defaults to 512 and the higher-level
  `ViewPipeline` requests 1024. `LightStats::shadowResolution` gives the chosen
  base side, zero with no active shadows. Empty cells count toward `atlasBytes`.
- The atlas caches reverse-Z faces independently of the camera and emitted
  color. Each moving group only invalidates intersecting or vacated faces.
  Geometry outside the camera can still cast a shadow in a visible light.
  The default is deterministic 3 × 3 weighted PCF with a geometric-normal
  offset and receiver-plane depth correction. Set `LightView::contactHardening`
  for a nine-tap blocker search and a source-radius-dependent filter with
  up to 7 × 7 taps on mixed boundaries. This approximates a penumbra with
  a 3.5 texel support limit. Zero-radius lights use fixed PCF. Volume
  samples use one tap in either mode.
- `SetGeometry` builds a hierarchy over the triangle batches in each
  motion group. Updating dirty faces uses a shared list of visible batches
  and one indexed draw per nonempty face. Partial updates also draw one
  scissored clear per dirty face. The depth cap excludes geometry, shared
  work lists, the light table and upload buffers. Large overlapping moving
  lights can still generate substantial work.
- `LightStats` reports active light count, occupied clusters, memberships,
  peak candidates, requested shadow overflows, assigned lights, face count,
  faces redrawn, caster draws and submitted triangles. `casterTests` counts
  hierarchy and leaf bounds checks, including moving-group validation.
  `maskBytes` measures
  active masks, `atlasBytes` measures atlas storage, and `bytes` measures
  device copies for the grid and dirty faces in this call.

## Verification

[SortedTransparency](include/NGIN/Renderer/Transparency.hpp) records a
back-to-front pass over a preserved color attachment and read-only depth.
The caller transitions the images to ColorAttachment and DepthRead, supplies
a depth key for each piece and binds a premultiplied pipeline inside the draw
callback. Split intersecting geometry first. After Hours sorts its parallel
panes along their common normal, so looking along the wall works too.

The standalone build enables CPU coverage and overflow tests. For offscreen
tests on Windows with both backends and validation available, use

```powershell
cmake -S Packages/NGIN.Renderer.Lighting -B build/m89-lighting -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_LIGHTING_TEST_D3D12=ON -DNGIN_LIGHTING_TEST_VULKAN=ON
cmake --build build/m89-lighting
ctest --test-dir build/m89-lighting --output-on-failure
```

The GPU tests compare 16 × 16 floating-point readbacks against exhaustive
shading at 32, 128 and 512 lights. They also check light-off darkness, spot
and point projections, hot-cache reuse, moving-caster invalidation and
disabling shadows independently of direct lighting. Combined shutter and
XYZ motion must match a static render of the same translated geometry.
The dense cases exercise the last of 3,072 shadow faces, 512 spot maps,
single-light invalidation and circuit switches. Sparse caster tests check
the hierarchy against a reference with both visible triangles adjacent.
See the [After Hours measurements](../../docs/plans/measurements/m1011-shadows.md)
for the tested workloads and caveats.

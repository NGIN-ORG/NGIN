# NGIN.Renderer.Lighting

An optional clustered forward pass for local point and spot lights. The package
owns its grid, shadow atlas and caster geometry. Materials retain ownership of
ambient light, indirect light, environment reflections, emission and compositing.
Zero local lights contribute exactly zero.

## View configuration

[Pipeline.hpp](include/NGIN/Renderer/Pipeline.hpp) defines the independent
choices for direct lighting, indirect transport, ray traversal, local
shadow quality and antialiasing. A default-constructed policy needs no
shadow atlas or ray geometry. Choose the supported features for a view
before creating resources. For example, a clustered view can rasterize
without a ray scene until diffuse GI or traced reflections are enabled.

```cpp
using namespace NGIN::Renderer;
Pipeline view{.indirect = IndirectMode::IrradianceProbes,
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
zero. This is an analytic local light model with a fixed-width shadow filter.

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
- Shadow budgets range from 0 to 8, default 4. Active, shadow-enabled lights
  receive slots in scene order. Further requests still illuminate the scene
  and increment `unshadowed`. An empty atlas uses one texel.
- `LightView::shadowResolution` defaults to 512. The standard layout reserves
  12 MiB of D32 per pair of slots. Spots through 60° half-angle use one
  1024² map. Wider spots and points use six 512² maps.
- Requesting 1024 or 2048 packs individual faces at a common resolution,
  capped at 96 MiB. Up to six faces can use 2048², up to 24 use 1024²,
  and heavier layouts use the standard allocation. The count includes
  disabled casters up to the slot budget, reserving cube faces first to
  avoid changing quality on circuit switches. `LightStats::shadowResolution`
  reports the chosen base size, zero with no shadows. Empty slots in the
  last row count toward `atlasBytes`.
- The atlas caches reverse-Z faces independently of the camera and emitted
  color. Each moving group only invalidates intersecting or vacated faces.
  Geometry outside the camera can still cast a shadow in a visible light.
  The default is deterministic 3 × 3 weighted PCF with a geometric-normal
  offset and receiver-plane depth correction. Set `LightView::contactHardening`
  for a nine-tap blocker search and a source-radius-dependent filter with
  up to 7 × 7 taps on mixed boundaries. This approximates a penumbra with
  a 3.5 texel support limit. Zero-radius lights use fixed PCF. Volume
  samples use one tap in either mode.
- `LightStats` reports active light count, occupied clusters, memberships,
  peak candidates, requested shadow overflows, assigned lights, face count,
  faces redrawn, caster draws and submitted triangles. `maskBytes` measures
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

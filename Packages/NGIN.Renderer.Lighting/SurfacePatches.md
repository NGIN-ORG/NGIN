# Surface irradiance caches

Choose `IndirectMode::SurfaceCache` in the [view policy](README.md#view-configuration)
when a renderer can provide ray-scene materials and diffuse receivers.
A patch stores incoming diffuse light, so changing the paint on the
receiving surface does not require baking that paint into its own sample.

Two placement strategies use [the same tangent-plane and normal tests](shaders/SurfacePatch.hlsli).

- [Meadow](../NGIN.Renderer.Terrain/shaders/SurfaceCache.hlsli) selects
  visible surfaces from depth and normals and reuses their history.
  [Gathering](../NGIN.Renderer.Terrain/shaders/CacheGather.cs.hlsl)
  weights compatible neighbours and can reject occluders in screen space.
- [After Hours](../NGIN.Renderer.Interior/src/Renderer.cpp) covers a
  bounded room at load time. Camera movement reuses the result, including
  samples outside the view. Lighting and geometry changes refresh all
  patches. This can make a moving lamp much more expensive than moving the
  camera. The two strategies use different storage and update schedules.

## Bounded rooms

[SurfacePatches::Build](include/NGIN/Renderer/SurfacePatches.hpp) takes
two triangle lists in metres and a callback that returns one unit normal
per triangle. The first list remains fixed. All triangles in the second
list share one translation, supplied separately when tracing and shading.
The callback receives the triangle number across both lists in that order.
Leave the second span empty for an entirely static mesh.

```cpp
using namespace NGIN::Renderer;
auto patches = SurfacePatches::Build(fixedVertices, movingVertices, 0.16f, normalAtTriangle);
```

1. Upload `patches.records` as a sampled RGBA32F texture. The dimensions
   are `SurfacePatches::Width` by `records.size() / SurfacePatches::Width`.
   Use the padded rows as returned. Keep the CPU and shader width at 512.
2. The header records the spacing, hash mask, offset of the anchors and
   patch count. Each bucket holds a half-open range of anchor indices.
   A pair of rows per anchor stores position and translation flag, then
   normal. The hash includes the motion flag. Lookup verifies the actual
   cell and flag, so colliding cells never share a sample by accident.
3. For each diffuse pass allocate an RGBA32F storage texture of width
   1024 and height `(patches.count + 511) / 512`. One thread group of
   64 lanes integrates each anchor. Dispatch 512 groups across and one
   group per row vertically. Adjacent columns hold irradiance divided
   by π for each side of the surface.
4. [SurfaceSolve.hlsli](shaders/SurfaceSolve.hlsli) needs a caller-supplied
   `Trace` function, an output texture named `cache` and the anchor reader
   from [SurfaceAtlas.hlsli](shaders/SurfaceAtlas.hlsli). Define
   `NGIN_PATCH_SLOT` with the reader's texture register and
   `NGIN_PATCH_VISIBLE(a,b,d)` with a visibility predicate. After Hours
   [uses the shutter opening](../NGIN.Renderer.Interior/shaders/Partition.hlsli).
   Define `PROBE_PASS` on compute paths and `REBOUND` on a second solve.
   Bind the first solution as a read-only texture named `field` during
   the second solve. A material binds the final solution as `field`.
   The [transport shader](../NGIN.Renderer.Interior/shaders/Transport.hlsli)
   demonstrates the complete binding and tracing contract. Supply the previous
   complete field as `previousSurface` and the zero-based batch in `target.w`.
   The four `refinement` values are the radiance limit, frame count per
   refinement, stripe count and zero-based stripe index. Refresh the full
   field on invalidation. Retain the scratch texture across stripes and
   finish its first bounce before starting the second. Ping-pong the final
   estimate, carrying unchanged texels through each dispatch. Never feed a
   final two-bounce estimate back as first-bounce input.
5. Call `LookupSurface` with the world position, geometric normal, aperture
   state and a four-component motion value. Supply zero for static objects
   or XYZ translation and W = 1 for the moving set. The material uses
   quadratic weights over 27 cells. Secondary rays use eight cells.

The host selects a ray count divisible by 64. Each hemisphere receives half.
After Hours uses 64 directions by default and 512 in its reference profile.
The default spacing is 16 cm in the workshop and 8 cm in the colour lab.
Use `--indirect surface --patch-size 0.12` to choose 12 cm. Finer spacing
increases occupancy, rebuild time and memory use. Each occupied cell retains
at most two planes per dominant axis. More complex geometry in one cell can
lose detail. Rotation, changing topology and independently moving groups
require rebuilding or extending the layout.

## Checks

[SurfaceTests.cpp](tests/SurfaceTests.cpp) checks coverage, plane separation,
motion and invalid input. [TestLighting.py](../../Examples/Engine.AfterHours/tools/TestLighting.py)
checks actual light transfer, closed-door leakage, translated geometry,
compute traversal and the direct-only path.

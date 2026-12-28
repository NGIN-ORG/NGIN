# Hello.Graphics

This executable checks the [native graphics API](../../docs/guides/ngin-graphics.md)
against CPU reference data. The [project](Hello.Graphics.nginproj) uses
Vulkan on Linux and builds both D3D12 and Vulkan on Windows. The default
path renders offscreen and has no windowing, SDL, Core, ECS or UI dependency.
The shader generator uses NGIN.Base on the build host.

## Run the staged example

Use a C++23 toolchain with `std::expected`, the Vulkan 1.3 SDK with
swapchain maintenance headers and a DXC that emits SPIR-V. On Windows also
install a recent Windows SDK with enhanced barriers and a DXC with the DXIL
validator. See the [shader compiler setup](../../Packages/NGIN.ShaderCompiler/)
and the [Vulkan](../../Packages/NGIN.Graphics.Backend.Vulkan/) and
[D3D12](../../Packages/NGIN.Graphics.Backend.D3D12/) device requirements.
For validation, install the Khronos validation layer or Windows Graphics Tools.

Run from the repository root with `ngin` on PATH.

```sh
ngin validate --project Examples/Hello.Graphics/Hello.Graphics.nginproj
ngin build --project Examples/Hello.Graphics/Hello.Graphics.nginproj --configuration Debug --output build/manual/Hello.Graphics
ngin run --project Examples/Hello.Graphics/Hello.Graphics.nginproj --configuration Debug --output build/manual/Hello.Graphics -- --vulkan --validation
```

Startup prints the adapter, driver, queue indices, draw and texture limits,
graphics timestamp properties, native mesh, task and ray query support and
available memory budget. See the [device inventory](../../docs/guides/ngin-graphics.md#device-inventory)
for the scope of each query.

On Windows use `--d3d12` to exercise the other provider. The program defaults
to D3D12 there. Software adapters require `--allow-software` and must pass
the feature checks. Each failed comparison exits with a nonzero status.

| Run | Evidence |
| --- | --- |
| Default | The [six-pass graph](src/main.cpp) uploads boxes, culls on compute, issues a counted indexed indirect draw into RGBA16F and reversed D32 depth, samples both targets, copies the results and makes readback visible to the host. A separate worker records each pass. |
| `--timings` | Measure the default graph with [GPU timestamps](../../docs/guides/ngin-graphics.md#measure-gpu-passes) on Vulkan or D3D12. Print pass dependencies, transient lifetimes, memory and the six GPU intervals. Combine with `--lighting` for the lighting benchmark. |
| `--lighting` | [Compare two lighting paths](src/Lighting.cpp) over full 2560 × 1440 images in both sparse and dense groves. Check coverage exactly and every color channel within one UNORM step. |
| `--meshlets` | [Compare a conifer meshlet](src/Meshlets.cpp) on counted indexed, direct mesh, counted mesh and task-amplified paths. Unsupported stages fall back to indexed drawing. |
| `--depth` | [Reduce a 9 × 7 reversed depth view](src/Depth.cpp) to 5 × 4 tiles on the compute queue. Sample mip 1 in layer 1, check odd edges and verify ranged uploads and readbacks on two sibling views. |
| `--materials` | [Stream 4,096 textures](src/Materials.cpp) through a non-uniform array. Replace alternating pages while three versions are in flight. Compare every texel in all three outputs. This test requires a 4,096-entry sampled texture table. |
| `--streaming` | [Reserve 16,384 logical IDs](src/Streaming.cpp) and stream a visible subset through a four-descriptor window. Sample fallback and promoted mip chains and retire the table contents before verifying three frame readbacks. |
| `--transients` | [Generate two compute grids](src/Transients.cpp) in a transient buffer, dispatch both indirectly and check all 24 output cells. Render two images and verify every pixel with and without physical texture reuse. |
| `--present` | The [optional window test](tests/Presentation.cpp) opens two Win32 or XCB windows, records the retained Settings panel, presents 24 frames with up to three in flight and rebuilds chains after resize. |

The default test compares 64 fully clipped, 64 fully visible and 100,032
partially visible candidates. The last case must produce 25,008 instances.
It checks the indirect arguments, count buffer and sorted visible IDs exactly.
Each occupied 4×4 cell must have a green center pixel. Empty centers must be
black. A mismatch between depth and HDR color resolves to magenta. The
readbacks and CPU waits are deliberate correctness checks.

### Compare forward and deferred frames

```sh
build/graphics-win/Hello.Graphics.exe --vulkan --lighting --timings
build/graphics-win/Hello.Graphics.exe --d3d12 --lighting --timings
```

Both graphs draw the same 8,192 [indexed conifers](src/Grove.hpp) into
reversed D32 depth. The [lighting model](shaders/Lighting.hlsli) uses a
directional light and four local lights per tile. The forward pass shades
geometry directly. The deferred path stores two RGBA8 targets for material
and normal, then samples them and depth in a fullscreen pass. Both paths
use matching material precision, RGBA16F radiance and the same tone mapper.

One Windows Release run on an RTX 4080 with NVIDIA 617.42, validation off,
gave the following median and p95 GPU intervals in microseconds. Each pair
of graphs alternated order for four warmup and 32 measured rounds. The
sum includes all graphics passes through display conversion. It excludes
geometry upload, CPU work, gaps between submissions and verification copies.
The command also reports CPU allocation, recording and submission time
before the host waits on each frame.

| API | Coverage | Forward median / p95 | Deferred median / p95 |
| --- | ---: | ---: | ---: |
| Vulkan | 23.8% | 79.2 / 79.8 | 114.2 / 114.9 |
| Vulkan | 91.6% | 134.3 / 145.8 | 184.0 / 197.9 |
| D3D12 | 23.8% | 101.4 / 101.4 | 163.8 / 166.9 |
| D3D12 | 91.6% | 180.2 / 181.2 | 260.1 / 262.1 |

Each pair matched coverage and differed by at most one RGB8 step across
3,686,400 pixels. Forward used 56.25 MiB of transient payload and deferred
used 70.31 MiB after reusing the material slot for display. Keep forward
as the default on this evidence. This fixture isolates opaque geometry and
lighting. It omits shadow maps, alpha masking, temporal filtering and
presentation from the interactive forest.

The [indirect compute check](../../docs/guides/ngin-graphics.md#dispatch-a-gpu-generated-compute-grid)
uses a [producer shader](shaders/PrepareGrid.cs.hlsl) to write a 1 × 1 × 1
grid at byte zero and a 2 × 3 × 4 grid at byte 12. The
[consumer](shaders/VisitGrid.cs.hlsl) increments each cell by its one-based
index. Only the origin belongs to both grids. The result exercises offset
selection, a graphics-to-compute wait and a second write that depends on
the first.

## Compare native mesh dispatch

Run `Hello.Graphics --vulkan --meshlets` and on Windows also run
`Hello.Graphics --d3d12 --meshlets`. One cull of 8,192 candidates writes
the shared list of 6,553 visible IDs, indexed arguments, mesh and task
grids and draw count. Each conifer has 28 local vertices and 24 triangles.
The [task stage](shaders/Grove.as.hlsl) distributes batches of up to 32
IDs to the mesh shader. The last batch exercises a partial group.
Readback follows every draw. The check compares sorted visible IDs with
the CPU reference, tests one coverage point per cell and compares all
2,097,152 RGBA8 pixels against indexed output, including quantized depth
in alpha.

An RTX 4080 on Windows with driver 617.42 gave the following GPU intervals
in microseconds at 2048 × 1024. The Release build alternated Vulkan and
D3D12 without validation, discarding one warm-up launch per API. Each
number is the median of seven launches. Each launch discarded the first
pass per path and took the median of seven more. A broken Overwolf layer
was excluded from these processes via `VK_LOADER_LAYERS_DISABLE=VK_LAYER_OWE_EXTMEM`.

| API | Indexed | Direct mesh | Counted mesh 32 lanes | Counted mesh 64 lanes | Task + mesh |
| --- | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 33.89 | 33.89 | 34.85 | 33.89 | 34.43 |
| D3D12 | 34.82 | 36.86 | 33.79 | 33.79 | 34.82 |

These are draw pass intervals for one fixed workload. Culling, readback
and presentation are outside the measured passes. The results are close
enough to keep the indexed baseline. Measure complete frames, occupancy
and bandwidth for the intended workload before changing a product default.

## Run the native test suite

The `Graphics.<api>.Texture` check uploads four sRGB mip levels, verifies
raw bytes including BC1, BC3, BC5 and BC7 on supporting hardware, and samples a filtered
chain and an anisotropic tail. On devices exposing three or more storage
slots it also draws a [masked depth pass](tests/Mask.ps.hlsl) and uses
[typed storage images](tests/Storage.cs.hlsl) to verify all 64 coverage
samples. This exercises an independent mip view as a compute destination.
On devices with independent attachment blending, the [two-output pass](tests/Pair.ps.hlsl)
also verifies color preservation, sRGB blending and read-only depth.
See the [sampling contract](../../docs/guides/ngin-graphics.md#filter-a-resident-mip-chain).
The fixture uses simple constant-color blocks so the expected values can
be checked independently of a compressor. [Direct3D block formats](https://learn.microsoft.com/en-us/windows/win32/direct3d11/texture-block-compression-in-direct3d-11)
and [BC7 mode 6](https://learn.microsoft.com/en-us/windows/win32/direct3d11/bc7-format-mode-reference).

The CMake harness builds the same sources and adds opt-in tests. For example,
on a Linux desktop with XCB headers, the NGIN.UI text dependencies, the SDKs
above and a compatible device, run the following from the repository root.

```sh
cmake -S Examples/Hello.Graphics -B build/graphics -G Ninja -DCMAKE_BUILD_TYPE=Debug \
  -DNGIN_GRAPHICS_EXAMPLE_VALIDATION=ON -DNGIN_GRAPHICS_EXAMPLE_WINDOW=ON \
  -DNGIN_GRAPHICS_BUILD_TESTS=ON -DNGIN_RENDER_GRAPH_BUILD_TESTS=ON \
  -DNGIN_GRAPHICS_VULKAN_BUILD_TESTS=ON -DNGIN_SHADER_COMPILER_BUILD_TESTS=ON \
  -DNGIN_UI_GRAPHICS_BUILD_TESTS=ON
cmake --build build/graphics
ctest --test-dir build/graphics --output-on-failure --no-tests=error
```

- For a headless run omit the window and UI switches. Add
  `-DNGIN_GRAPHICS_EXAMPLE_SOFTWARE=ON` to permit software adapters.
- For a separate native Wayland window add
  `-DNGIN_GRAPHICS_VULKAN_BUILD_WAYLAND_TEST=ON` and the
  [Wayland development tools](../../Packages/NGIN.Graphics.Backend.Vulkan/README.md#native-checks).
- On Windows the harness registers common tests for both APIs. Add
  `-DNGIN_GRAPHICS_D3D12_BUILD_TESTS=ON` for the provider's additional
  descriptor and HWND checks. Use `clang-cl` in a Visual Studio developer
  shell if MSVC rejects the existing NGIN.Base SIMD constexpr functions.
- On a Windows desktop add `-DNGIN_GRAPHICS_EXAMPLE_HDR=ON` to test
  [linear FP16 output](tests/Hdr.cpp). The check reads back values above
  one and below zero and requests scRGB on a hidden window. It retries SDR
  on unsupported outputs and prints the actual mode. It leaves display
  settings unchanged.
- The window switch adds the UI adapter only to this test harness. An
  application using the project system can select the
  [renderer package](../../Packages/NGIN.UI.Renderer.Graphics/) directly.
- The separate `NGINGraphicsCameraTests` executable compares Foundation
  and [HLSL](tests/Camera.cs.hlsl) clip coordinates using the
  [engine conventions](../../docs/guides/engine-coordinates.md). Run
  `ctest --test-dir build/graphics -R Camera --output-on-failure` for the
  enabled providers. The visibility executable retains its existing dependencies.

## Check portable triangle queries

The [triangle fixture](tests/RayQuery.cpp) builds an opaque triangle list
and checks nearest-hit IDs, distances and a miss through the same
[compute shader](tests/Triangles.ray.cs.hlsl) on Vulkan and D3D12. It
also moves a triangle and restores it using two successive out-of-place
refits. All three handles must retain their own hit results. The test
checks reflection, malformed inputs, topology changes, resource lifetime
and the dependency between graphics and compute. CTest skips adapters
without usable inline queries.

```powershell
cmake -S Examples/Hello.Graphics -B build/rays86 -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_GRAPHICS_EXAMPLE_RAY_QUERIES=ON -DNGIN_GRAPHICS_EXAMPLE_VALIDATION=ON
cmake --build build/rays86 --target NGINRayQueryTests
ctest --test-dir build/rays86 -R Triangles --output-on-failure -V
```

## Measure inline ray shadows

The [Timber test](tests/Timber.cpp) is an opt-in D3D12 experiment on
Windows. Its [compute shader](tests/Timber.cs.hlsl) requires DXR 1.1 and
Shader Model 6.5. CTest reports a skip when no eligible hardware adapter
is present. Use a Visual Studio developer shell and DXC with DXIL signing.

```powershell
cmake -S Examples/Hello.Graphics -B build/timber -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_GRAPHICS_EXAMPLE_DXR=ON -DNGIN_GRAPHICS_EXAMPLE_VALIDATION=ON
cmake --build build/timber --target NGINTimberTests
ctest --test-dir build/timber -R RayQueries --output-on-failure -V
Push-Location build/timber
.\NGINTimberTests.exe --capture
Pop-Location
```

The direct invocation omits validation for timing and writes two 512 × 512
grayscale masks, `timber-still.pgm` and `timber-gust.pgm`. Dark pixels lie in
shadow. Each sample casts one ray from a ground cell toward the sun. The
[CPU reference](tests/Timber.hpp) projects every triangle onto the ground
along the same light vector. The test compares every pixel, reports edge
differences within a barycentric tolerance of 0.0001 and fails on any other
difference. Refit and rebuild must agree exactly for both states.

The synthetic 128 m stand contains 961 opaque conifers, 38,440 triangles
and a winding clearing. Two preuploaded vertex buffers provide identical
topology with different wind deformation. Each round builds or refits a
bottom-level acceleration structure (BLAS) for all triangles and a
top-level acceleration structure (TLAS) for its single instance. Updates
reuse the source allocation in place. [D3D12 update flags](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ne-d3d12-d3d12_raytracing_acceleration_structure_build_flags)
and [acceleration structure build contract](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_build_raytracing_acceleration_structure_desc).

On an RTX 4080 with driver 617.42, 109,735 of 262,144 rays hit still trees
and 97,876 hit wind-deformed trees. Wind changed 18,511 pixels. Both states
matched the CPU reference exactly. BLAS, TLAS and shared scratch requested
2,434,944, 2,304 and 155,392 bytes respectively. Seven validation-off
Release launches measured the following median GPU intervals in microseconds.
Each launch ran one warm-up and eight alternating poses per strategy. The
total has its own timestamp interval.

| Strategy | BLAS | TLAS | Trace | Total |
| --- | ---: | ---: | ---: | ---: |
| Rebuild | 239.62 | 21.50 | 18.94 | 279.04 |
| Refit | 61.44 | 8.19 | 18.94 | 89.09 |

Keep the experiment disabled by default. These timings exclude deformation,
uploads and readback. The fixture leaves masked foliage, streaming changes,
long refit sequences and full forest frame costs unqualified.

## Measure virtual terrain and paged shadows

Enable the [paging trial](tests/Paging.cpp) in the native harness. It runs
on Vulkan and D3D12. CTest skips adapters without 34 sampled descriptors,
17 array layers, 2048-square textures or GPU timestamps. It also skips when
the reported remaining device budget is below 128 MiB for the combined
test resources. The forest reference profile stays unchanged.

```sh
cmake -S Examples/Hello.Graphics -B build/pages -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_GRAPHICS_EXAMPLE_PAGING=ON -DNGIN_GRAPHICS_EXAMPLE_VALIDATION=ON
cmake --build build/pages --target NGINPagingTests
ctest --test-dir build/pages -R Paging --output-on-failure -V
cd build/pages
./NGINPagingTests Vulkan --capture
```

On Windows use `D3D12` to select the second provider. Use
`-DNGIN_GRAPHICS_EXAMPLE_SOFTWARE=ON` for software CTests and
`--allow-software` for direct runs. Direct invocation leaves validation off
unless given `--validation`. Capture writes shaded PPMs and shadow PGM masks
for ticks 0, 277 (gust) and 690 (flight). White mask pixels are fully
occluded. Each view has resident, pinned coarse and paged results.

The [cache](tests/PageCache.hpp) follows the ten XZ key positions of the
[Briar route](../Engine.Forest/content/briar.scene.json) on the 128 m Timber
stand. Fifteen views include a stationary repeat, a wind-only update, a wide
flight, a distant cut and a return. Each resolves 256 × 256 orthographic
ground receivers. The CPU knows the exact footprint and requests pages
including the second filter tap. General perspective scenes would need
visibility feedback. [Streaming virtual texturing](https://dev.epicgames.com/documentation/en-us/unreal-engine/streaming-virtual-texturing-in-unreal-engine).

One table maps two 2048 × 2048 virtual fields, RGBA8 terrain and D32 sunlight
depth, to 16 pairs of 128 × 128 tiles. Screen-center pages take priority.
Hits are pinned for the current view before least recently used slots
are replaced. A gust invalidates shadows independently of terrain, including
off-screen pages when reused. [Virtual shadow map cache invalidation](https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine).
The graph uploads terrain misses and rasterizes conservative triangle bins
into dirty shadow layers. The [resolve](tests/ResolvePages.cs.hlsl) maps
all four taps separately for equal-weight bilinear color and 2 × 2 PCF at
half-texel positions. If any tap misses, all four use the pinned 128-square
maps. Adjacent atlas slots can contain unrelated data. [Tile filtering](https://developer.nvidia.com/gpugems/gpugems2/part-ii-shading-lighting-and-shadows/chapter-12-tile-based-texture-mapping).

The two page pools cost 2,097,152 bytes, plus 131,072 bytes pinned and
1,036 bytes for the table. The 2,229,260-byte logical total compares with
33,554,432 bytes for both resident maps. This excludes native alignment,
geometry, descriptors and test resources. The experiment keeps a CPU-visible
16 MiB terrain upload plus its coarse mip, both wind poses with 661,776 and
581,916 bytes of page indices, the reference maps and all readbacks.
It measures device cache residency and transfers. Disk streaming, sparse
hardware residency, anisotropic filtering and background decode are outside
the test.

Windows RTX 4080 Vulkan and D3D12 and WSL Vulkan llvmpipe agreed on all
946,446 fine pixels including 14,577 cross-page footprints. All 36,594
fallback pixels matched the coarse path during the flight. Compared with
full resolution, 33,437 of those changed color and 5,640 changed shadow.
Wind changed 5,051 shadow values in the stationary view. The 175 requests
caused 55 terrain uploads, 65 shadow updates and 39 evictions.

Median GPU microseconds on the RTX 4080 across seven validation-off Release
launches follow one warm-up launch. Each row accumulates one pass type over
the entire 15-view sequence. These are queue intervals. They include first
use and may overlap. The D3D12 resident resolve includes its first compute
dispatch. Readback and common geometry setup are excluded from the table.

| Pass | Calls | Vulkan | D3D12 |
| --- | ---: | ---: | ---: |
| Resident terrain upload | 1 | 1289.73 | 705.18 |
| Pinned terrain upload | 1 | 3.52 | 5.31 |
| Page terrain uploads | 9 | 265.18 | 258.37 |
| Page table updates | 15 | 23.52 | 16.38 |
| Resident shadow | 3 | 121.92 | 138.24 |
| Pinned shadow | 3 | 18.34 | 16.38 |
| Page shadows | 10 | 64.45 | 68.61 |
| Resident resolve | 15 | 50.78 | 99.33 |
| Pinned resolve | 15 | 45.28 | 69.63 |
| Page resolve | 15 | 54.21 | 78.85 |

Keep both experiments opt-in. Paging lowers resident texture bytes and cold
transfer work here, but the flight visibly loses terrain detail. Shadow
raster time falls in this mostly static workload. Continuous wind would
invalidate many more pages. Before adopting either path, compare moving
forest captures, foliage masking, camera feedback latency and frame costs
against the existing materials and cascades.

## Linux OpenGL visibility checks

The native CMake harness also supports the [GLX provider](../../Packages/NGIN.Graphics.Backend.OpenGL/README.md).
Configure with `-DNGIN_GRAPHICS_EXAMPLE_OPENGL=ON` and install the
`spirv-cross` host tool. This enables `--opengl` for the six-pass visibility
and transient reuse checks and the indexed meshlet fallback. These require a working X display. The 4,096-image
material test and Settings presentation check remain on Vulkan and D3D12.
The staged project keeps its original provider selection.

On WSLg, run the following commands after building the harness.

```sh
GALLIUM_DRIVER=d3d12 ./build/graphics/Hello.Graphics --opengl --validation
GALLIUM_DRIVER=d3d12 ./build/graphics/Hello.Graphics --opengl --transients
```

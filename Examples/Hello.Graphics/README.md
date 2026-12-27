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
| `--timings` | Measure the same graph with [GPU timestamps](../../docs/guides/ngin-graphics.md#measure-gpu-passes) on Vulkan or D3D12. Check all six intervals and report each in microseconds. Use this flag separately from materials, transients and presentation. |
| `--meshlets` | [Compare a conifer meshlet](src/Meshlets.cpp) on counted indexed, direct mesh, counted mesh and task-amplified paths. Unsupported stages fall back to indexed drawing. |
| `--depth` | [Reduce a 9 × 7 reversed depth view](src/Depth.cpp) to 5 × 4 tiles on the compute queue. Sample mip 1 in layer 1, check odd edges and verify ranged uploads and readbacks on two sibling views. |
| `--materials` | [Stream 4,096 textures](src/Materials.cpp) through a non-uniform array. Replace alternating pages while three versions are in flight. Compare every texel in all three outputs. This test requires a 4,096-entry sampled texture table. |
| `--transients` | [Render two images](src/Transients.cpp) and check every pixel twice. The second run reuses a single physical texture across graphics and copy work. |
| `--present` | The [optional window test](tests/Presentation.cpp) opens two Win32 or XCB windows, records the retained Settings panel, presents 24 frames with up to three in flight and rebuilds chains after resize. |

The default test compares 64 fully clipped, 64 fully visible and 100,032
partially visible candidates. The last case must produce 25,008 instances.
It checks the indirect arguments, count buffer and sorted visible IDs exactly.
Each occupied 4×4 cell must have a green center pixel. Empty centers must be
black. A mismatch between depth and HDR color resolves to magenta. The
readbacks and CPU waits are deliberate correctness checks.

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

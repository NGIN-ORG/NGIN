# Porto Lume

A 40-second camera tour of a Mediterranean fishing village, rendered with
[NGIN.Graphics](../../docs/guides/ngin-graphics.md) and NGIN.RenderGraph.
The [scene](src/Scene.cpp) builds the harbor, lighthouse, hillside houses,
boats and distant headlands in 3D. The camera, light, water, gulls and boats
move independently. All geometry and material recipes ship in this project.

![A frame from the Vulkan renderer looking across the sailboats toward the lighthouse and quayside](docs/porto-lume.jpg)

## Edit and play

Run `./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Harbor -Api d3d12` from
the root in a Windows developer shell. Choose `-Api vulkan` to change API.
Use `-NoBuild` on subsequent launches. Select the lighthouse or a boat
in the hierarchy, move it and press **F5** for the animated camera tour.
During the tour, use **Space** to hold the camera rail, left drag to orbit,
wheel to zoom, **H** for shadows, **T** for streaming and **R** to restart.
**F7** pauses game ticks, **F6** advances one tick and **F5** stops.

The [document](content/harbor.scene.json) contains 18 houses, seven boats,
a café, the bell tower and the lighthouse. The shoreline, bridge, docks,
water, gulls and tour path remain procedural. Local transforms change the
generated parts, including the pivots of moving boats. The editor uses a
small marker pack from [Harbor.Preview](Harbor.Preview.nginproj) for its
cooked fallback. The lit view and player share the
[Harbor renderer](../../Packages/NGIN.Renderer.Harbor/README.md).

Save with **Ctrl+S** and restage to refresh the standalone scene. To see
the edit without staging again, pass the saved source explicitly.

```powershell
$app = 'build/players/Graphics.Harbor/stage/bin/Graphics.Harbor.exe'
& $app --d3d12 --scene Examples/Graphics.Harbor/content/harbor.scene.json
```

With no explicit path the executable reads the staged `harbor.scene.json`
when present. Unstaged runs without a document use the original layout.

## Run the demo

From the repository root, with `ngin` on PATH, run the [project](Graphics.Harbor.nginproj).

```sh
ngin validate --project Examples/Graphics.Harbor/Graphics.Harbor.nginproj
ngin build --project Examples/Graphics.Harbor/Graphics.Harbor.nginproj --configuration Release --output build/manual/Graphics.Harbor
ngin run --project Examples/Graphics.Harbor/Graphics.Harbor.nginproj --configuration Release --output build/manual/Graphics.Harbor
```

Append `--` and the desired application flags to the run command. For example,
use `-- --vulkan --allow-software --validation` to allow a Vulkan software
adapter and enable the Khronos validation layer. The window title shows the
API, frame rate, resident material bytes in KiB and replacement count.

| Input | Effect |
| --- | --- |
| Space | Pause or resume camera travel, sunlight and animation |
| Left drag and mouse wheel | Orbit the current point of interest and change the distance, including while paused |
| R | Clear orbit adjustments and resume from the starting time |
| H | Toggle sun shadows |
| T | Freeze or resume texture residency changes |
| Escape | Close the window |

The [camera](src/Camera.hpp) follows two closed Catmull–Rom curves for position
and aim. Try `--time 10` for the lighthouse and bridge, or `--time 30` for the
quay. Use `--width`, `--height` and `--shadow-size` to change the initial
1280×720 window and 2048×2048 shadow map. `--frames N` exits after N presents.

## Requirements

- Use C++23 with `std::expected`, Vulkan 1.3 headers and loader, and
  [DXC](../../Packages/NGIN.ShaderCompiler/) with SPIR-V support. Shader
  compilation runs at build time. The shader tool uses NGIN.Base on the host.
- Linux uses [Vulkan](../../Packages/NGIN.Graphics.Backend.Vulkan/) and an
  XCB window on X11 or XWayland. Install XCB development files and X11 keysym
  headers. Vulkan capture and verification work without a display server.
- Windows builds both providers and defaults to
  [D3D12](../../Packages/NGIN.Graphics.Backend.D3D12/). Use a recent Windows
  SDK with enhanced barriers and a DXC with the DXIL validator. Select
  `--vulkan` or `--d3d12` to compare the same content in a Win32 window.
  See [Windows build notes](../Hello.Graphics/README.md#run-the-native-test-suite)
  for host compiler requirements.
- The scene needs counted indexed indirect draws, nine sampled textures per
  layout and non-uniform indexing on Vulkan and D3D12. Vulkan shaders using HLSL `clip` may
  require `shaderDemoteToHelperInvocation`. Windowed Vulkan also requires
  the provider's surface and swapchain maintenance extensions.

## Follow a frame

The [renderer](../../Packages/NGIN.Renderer.Harbor/src/Renderer.cpp) partitions opaque triangles into four-metre
cells once. Animated bounds include the gulls' flight and the swing of the
masts. Three sets of camera and indirect buffers rotate through the frame loop.

1. Upload the camera and reset the draw count. A [compute pass](../../Packages/NGIN.Renderer.Harbor/shaders/Cull.cs.hlsl)
   culls the cells against the frustum and compacts indexed draw arguments.
2. Render opaque casters from the moving sun into a D32 depth-only target.
   Off-camera objects can still cast shadows. The [lighting shader](../../Packages/NGIN.Renderer.Harbor/shaders/Light.hlsli)
   uses slope-dependent bias and weighted percentage-closer filtering.
3. Render a half-resolution mirrored view clipped at sea level. The same
   [vertex animation](../../Packages/NGIN.Renderer.Harbor/shaders/Inputs.hlsli) drives the shadow, reflection and
   main views.
4. Issue the counted draw, shade materials under direct light and sky fill,
   and render the [water](../../Packages/NGIN.Renderer.Harbor/shaders/Water.ps.hlsl) and sky. This pass uses
   RGBA16F color and reversed D32 depth with an infinite far plane.
5. [Filter edges, shade contacts and tone map](../../Packages/NGIN.Renderer.Harbor/shaders/Display.ps.hlsl) into
   the acquired image. Present once. Only offscreen captures copy pixels
   and the visibility count back to the CPU.

## Inspect texture streaming

On first use the [streamer](src/Streaming.cpp) cooks eight material packs
with 64, 128, 256 and 512 pixel square levels. RGBA8 stores brightness, two
normal components and roughness. The default cache lives under
`$XDG_CACHE_HOME/ngin/harbor` (usually `~/.cache/ngin/harbor`) or
`%LOCALAPPDATA%/NGIN/Harbor`. Set `--cache DIR` to choose another directory.
Use `--cook` to build or verify every level without creating a graphics device.
Missing, obsolete and damaged packs are regenerated from the recipes.

The viewer starts with 64×64 maps. A worker reads higher or lower resolutions
from disk as camera distance changes. A retention bias reduces churn at level
boundaries. The render thread discards stale results and publishes at most
one new image per update after submitting its upload. Recorded frames retain
their old descriptors and images until the GPU finishes.

`--budget-kib 3072` sets the default cap for the currently published material
pixels. The minimum is 128 KiB. Try `--budget-kib 512` to force more competition
for detail, or `--no-streaming` to keep all fallback levels. The cap excludes
two upload slots, images retained by in-flight work, driver allocation overhead
and render targets. This implementation replaces whole images at different
resolutions. It does not use sparse residency or update individual GPU mips.

## Capture and test

Append one of these sets of arguments after `--` in the run command. Use an
absolute output path when running through the staged launcher.

| Arguments | Result |
| --- | --- |
| `--capture harbor.ppm --width 1920 --height 1080 --shadow-size 3072` | Reproduce the opening view above as an RGB PPM |
| `--sequence frames --frames 960 --step 0.0416666667` | Write one camera tour at 24 frames per second as numbered PPMs |
| `--no-shadows --capture unshadowed.ppm` | Render the same view without sun shadows |
| `--verify --width 512 --height 288 --shadow-size 768` | Compare GPU images and culling counts and check eviction and repopulation |

Captures wait for the first view's desired levels, then advance at most one
disk request per frame. The interactive viewer polls the worker without
waiting. The image check holds time, camera or texture selection fixed to
isolate each change. It checks differences in RGB pixels, avoiding a
driver-specific image hash. It uses the default texture budget.

The native test harness also exercises window input and presentation when
a desktop is available. Run from the repository root.

```sh
cmake -S Examples/Graphics.Harbor -B build/harbor -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DNGIN_HARBOR_VALIDATION=ON -DNGIN_HARBOR_WINDOW_TESTS=ON
cmake --build build/harbor
ctest --test-dir build/harbor --output-on-failure --no-tests=error
```

Omit the window switch on a headless system. Add `-DNGIN_HARBOR_SOFTWARE=ON`
to permit software adapters. Windows registers the scene checks for both
APIs. For camera, geometry and cache corruption tests without DXC, a GPU SDK
or a display, run the standalone content test.

```sh
cmake -S Examples/Graphics.Harbor/tests -B build/harbor-cpu -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/harbor-cpu
ctest --test-dir build/harbor-cpu --output-on-failure --no-tests=error
```

## Linux OpenGL checks

Configure the native harness with `-DNGIN_HARBOR_OPENGL=ON` for the optional
[GLX provider](../../Packages/NGIN.Graphics.Backend.OpenGL/README.md).
Install the `spirv-cross` host tool and use an X11 or XWayland display.
The GLSL variant uses eight constant sampler indices for the streamed
materials. The Vulkan and D3D12 paths retain non-uniform texture indexing.
The staged project keeps its original provider selection.

On WSLg, run the following commands after building the harness.

```sh
GALLIUM_DRIVER=d3d12 ./build/harbor/Graphics.Harbor --opengl --validation --verify --width 512 --height 288 --shadow-size 768
GALLIUM_DRIVER=d3d12 ./build/harbor/Graphics.Harbor --opengl
```

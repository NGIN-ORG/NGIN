# Briar

Collect five amber crystals along a woodland trail. Turn off gravity-driven
projectiles or fireflies while you play, then switch to an editable block
world and try the same trail again. Both worlds use the same input, simulation
plugins, camera, shaders and GPU visibility pass.

![Briar on Vulkan. Sunbeams light a woodland path past a birch and an amber crystal.](docs/briar.jpg)

## Play

Run from the repository root with the [NGIN CLI](../../docs/getting-started/installation.md)
on PATH. Use a C++23 toolchain, the Vulkan SDK and a DXC with SPIR-V support.
The Linux project also uses the `spirv-cross` host tool, OpenGL/GLX, Xlib
and XCB development files, and an X11 or XWayland display for play.
For Ubuntu with DXC and Vulkan already set up, install `spirv-cross`,
`libgl-dev`, `libglx-dev`, `libx11-dev` and `libxcb1-dev`.
Windows also needs a recent Windows SDK and DXIL validation support. See
[Hello.Graphics](../Hello.Graphics/README.md) for provider requirements.

```sh
ngin validate --project Examples/Engine.Forest/Engine.Forest.nginproj
ngin build --project Examples/Engine.Forest/Engine.Forest.nginproj --configuration Release --output build/manual/Engine.Forest
ngin run --project Examples/Engine.Forest/Engine.Forest.nginproj --configuration Release --output build/manual/Engine.Forest
```

Append `--` and application flags to the run command. Windows defaults to
D3D12 and accepts `--vulkan`. Linux prefers Vulkan and accepts `--opengl`.
To test software Vulkan such as llvmpipe when no hardware Vulkan adapter
is available, use `-- --vulkan --allow-software --width 800 --height 450 --shadow-size 1024`.
Add `--still-air` to stop vegetation movement. This allows the renderer to
reuse sun depth while walking. Press G to restore wind. Try `--voxel`,
`--dusk` or `--no-hud` for alternative starting views.

### Check the renderer in WSL

With WSLg and `/dev/dxg`, start the player normally. Briar first checks
for hardware Vulkan. If that fails it tries [OpenGL 4.6](../../Packages/NGIN.Graphics.Backend.OpenGL/README.md)
through Mesa D3D12. Startup prints the selected API, adapter and driver.
For example, `OpenGL | D3D12 (NVIDIA GeForce RTX 4080)` means the Windows
GPU is rendering. Software Vulkan is a last resort that requires
`--allow-software` and prints a CPU warning. Explicit API flags bypass
automatic fallback.

```sh
./build/forest/Engine.Forest
./build/forest/Engine.Forest --opengl --validation --verify
```

Briar sets `GALLIUM_DRIVER=d3d12` inside the WSL process when no explicit
driver or software override is present. To pick an adapter on a multi-GPU
machine, try `MESA_D3D12_DEFAULT_ADAPTER_NAME=NVIDIA ./build/forest/Engine.Forest --opengl`.
GLX requires a working `DISPLAY` even for captures. On a headless host,
use `--vulkan`. Run `vulkaninfo --summary` to check Vulkan devices separately.

### Windows build

On Windows, use an x64 Visual Studio developer shell with clang-cl, Ninja,
a Vulkan SDK with SPIR-V DXC and Windows SDK DXC with DXIL validation.
Build on a machine authorized to run local developer executables. The shader
compiler runs during the build.

The [Windows baseline](../../docs/plans/measurements/briar-win-4080.md)
records the tested RTX 4080 configuration, validation setup and results.

```powershell
cmake -S Examples/Engine.Forest -B build/briar-win -G Ninja -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=Release
cmake --build build/briar-win --target Engine.Forest
.\build\briar-win\Engine.Forest.exe --d3d12
```

### Compare frame delivery

Pass `--benchmark 600` to walk toward each crystal at a fixed simulation
step of 1/60 s per presented frame. The route restarts after the last crystal.
The player requests VSync off, ignores gameplay input and discards 30 warmup
frames before collecting the requested number of intervals between successful
present calls. The desktop compositor may still pace presentation. Closing
the window, resizing it or pressing Escape interrupts the run. The benchmark
also rejects a drawable smaller or larger than the requested size. Use the same
viewport, shadow size, starting world, wind, light and HUD on each machine.

```sh
./build/forest/Engine.Forest --benchmark 600 --width 1280 --height 720 --shadow-size 2048 --record trail.json
```

The report includes average FPS, nearest-rank p50, p95, p99 and worst
interval in milliseconds. These are host observations including any time
blocked by presentation. GPU timestamps and input latency require separate
measurements. Keep validation disabled for timing runs. Use `--record FILE`
with `--benchmark` to write the completed run to JSON, including adapter,
driver, compiler, arguments, settings, timing method and interval statistics.
Supply an absolute path when running through the staged launcher. The
configuration field is null when no build configuration label was provided.

The `capabilities` object records the provider's limits, native mesh and
task shader inventory, graphics timestamp properties and a local memory
snapshot after draining the last frame. Unknown values are null. A native
feature can be available even when no portable pipeline uses it.

For frame pacing diagnostics add `--trace` to `--benchmark 10000 --record trail.json`.
This writes `trail.json.csv` after measurement. Each row partitions a host
interval into time through event polling and acquisition (including retries
and previous-frame bookkeeping), update through submission (including frame
slot waits), and the present call through the end timestamp. The three
durations are in nanoseconds. Their sum recovers the original interval.
The trace adds two clock reads per frame and reserves 24 bytes per sample.
Use untraced runs for the primary comparison.

### Cost of the woodland detail

The grove grew from 179,861 to 251,771 triangles. The table compares the
previous grove and the new one on the same RTX 4080, NVIDIA 617.42 and
Windows clang-cl 22.1.8 Release build setup. Each column gives the median
of three runs of the fixed route at 2560 × 1440 with 30 warmup frames and
600 measured intervals per run. Both versions ran with daylight, wind,
HUD and 2048² shadows. Validation and tracing were off.

| API | Grove | Presents/s | p50 ms | p95 ms |
| --- | --- | ---: | ---: | ---: |
| Vulkan | Previous | 881.9 | 1.093 | 1.686 |
| Vulkan | Updated | 804.8 | 1.171 | 1.885 |
| D3D12 | Previous | 744.7 | 1.112 | 2.908 |
| D3D12 | Updated | 641.1 | 1.184 | 3.434 |

The [12 individual runs](../../docs/plans/measurements/briar-woodland-win-4080.json)
are short host measurements. Presentation varied across runs,
especially on D3D12, which ranged from 568 to 655 presents/s on the
updated grove. GPU time for individual effects remains unmeasured.

## Controls

| Control | Action |
| --- | --- |
| WASD, Shift, Space | Move, run, jump |
| Left drag or arrows, wheel | Look around and zoom |
| F, then Q or E | Toggle flight, descend or climb |
| Enter or right click | Throw a ball. Watch for sparks when it hits the ground. |
| 1 and 2 | Toggle the physics and particle plugins independently. Stopping a plugin clears its objects. |
| V | Switch worlds and restart the trail |
| B and X | In voxel mode, aim at a block within nine metres and place or remove one. Delete also removes. |
| Z and Y | Undo and redo voxel edits. The last 512 edits stay in memory across world switches until exit. |
| N, C and G | Change the light, toggle shadows and toggle wind |
| Tab and H | Show controls and hide or restore the HUD |
| P, R and Escape | Pause simulation, restart the trail and exit |

Walk near each crystal in sequence. A gold arrow at the edge points back
toward an offscreen crystal. Restarting keeps voxel edits. Flight and movement
follow terrain height. Trees, rocks, vertical walls and overhangs have no
solid collision geometry in this demo.

## Edit the bell crossing

The [route scene](content/briar.scene.json) places a moss gate, its two
lanterns, a footbridge and lamp, the brook and an amber shrine. The player
loads `briar.scene.json` beside its executable by default. Pass
`--scene Examples/Engine.Forest/content/briar.scene.json` to play edits from
source directly. The voxel world stays separate.

For the [native editor](../../Tools/NGIN.Editor/README.md), build an optional
preview pack. From the repository root, after configuring the Windows builds
shown in the guides, run

```powershell
cmake --build build/briar-win --target ForestRoutePack
.\build\editor-win\NGIN.Editor.exe --scene Examples/Engine.Forest/content/briar.scene.json --pack build/briar-win/briar.ngap
.\build\briar-win\Engine.Forest.exe --scene Examples/Engine.Forest/content/briar.scene.json
```

The preview tool emits v1 source meshes under the build directory, then
uses the existing asset cooker. It shares the player's landmark geometry,
with an RGB555 palette for the editor. Its 32 m terrain cutout omits grass
and wildflowers. The player generates full detail, animation and lighting
from the same mesh IDs and ECS world poses. Editing transforms requires no
recook. Keep the terrain reference at the origin. Its shape and the river
channel are procedural. The bridge deck supplies a walkable surface for
the camera, particles and projectiles. Lanterns follow parent transforms
and this scene supports three lantern lights. All meshes and colors are
original to this repository.

## What runs

- [NGIN.Platform](../../Packages/NGIN.Platform/README.md) samples native
  keyboard and pointer events. [Game](src/Game.cpp) also consumes synthetic
  input for the headless traversal test.
- [NGIN.Engine](../../Packages/NGIN.Engine/README.md) advances the optional
  physics and particle plugins at 120 Hz. The application owns the variable
  rate camera and gameplay. Plugins are statically registered. A game can
  supply its own plugin and terrain callback without linking a renderer.
- [Grove](src/Grove.cpp) generates the terrain, trees, ground cover, rocks
  and block field. Walk under the maple to see folded leaf sprays, drooping
  spruce branches, daisies and spotted mushrooms. Voxel editing uses grid
  ray traversal and exposes only faces next to air. Each successful edit
  rebuilds the whole mesh and waits for prior frames. Large or continually
  changing worlds need chunk updates.
- [Mesh](src/Mesh.hpp) spatially sorts triangles and builds conservative
  bounds for groups of up to 64 triangles. [Compute](shaders/Cull.cs.hlsl)
  rejects groups outside the camera frustum and compacts indexed indirect
  draws. The [renderer](src/Renderer.cpp) renders sun depth independently,
  reuses it when the scene and light are unchanged, then draws HDR color,
  projected particles, depth-based contact shading, tone mapping and the HUD.
- [Wind](shaders/Inputs.hlsli) uses one byte of each vertex tint for a
  root-to-tip weight. It pins grass and flower roots in the shadow and
  color passes. For background on painting stiffness into vertex colors,
  see [Tiago Sousa's vegetation chapter in GPU Gems 3](https://developer.nvidia.com/gpugems/gpugems3/part-iii-rendering/chapter-16-vegetation-procedural-animation-and-shading-crysis).
  [Material shading](shaders/Forest.ps.hlsl) generates bark grain, moss and
  trail grit. The canopy uses coordinates from before wind deformation.
  Each crystal emits a pulsing local light without an additional shadow map.
  The [display pass](shaders/Display.ps.hlsl) filters sun shafts stored
  in HDR alpha independently of the surface colors.
  The draw path uses ordinary vertex shaders. Native mesh shaders, Hi-Z,
  streaming, a general editor and physical GPU qualification are still in
  the [engine plan in the documentation index](../../docs/README.md#work-on-ngin-itself).

## Verify

The native test harness builds the same player and the CPU fixtures. Remove
the software flag to require hardware. Add `-DNGIN_FOREST_WINDOW=ON` and
`-DNGIN_PLATFORM_WINDOW_TESTS=ON` for desktop checks. Validation requires the
corresponding native validation layers. The CMake harness detects the GL
dependencies. Pass `-DNGIN_FOREST_OPENGL=ON` to require them or `OFF` for
a Vulkan-only Linux build. OpenGL tests require `NGIN_FOREST_WINDOW=ON`.
Add `-DNGIN_GRAPHICS_OPENGL_BUILD_TESTS=ON` for provider checks.

```sh
cmake -S Examples/Engine.Forest -B build/forest -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_FOREST_SOFTWARE=ON -DNGIN_FOREST_VALIDATION=ON -DNGIN_ENGINE_BUILD_TESTS=ON -DNGIN_PLATFORM_BUILD_TESTS=ON
cmake --build build/forest
ctest --test-dir build/forest --output-on-failure --no-tests=error
./build/forest/Engine.Forest
```

For offscreen use, `--capture view.ppm` writes an RGB frame and `--verify`
compares GPU-culling results with full geometry, checks changes in shadows,
wind, motion and world selection, then places and undoes a block. Comparisons count
pixels with a summed absolute RGB difference above 20 and tolerate up to
0.1% differing pixels for culling and undo. Use `--frames 15` for a bounded
window run. Normal playback does not read back the visibility counter or pixels.

Use `--capture view.ppm --trail-step 195` to capture a specific point along
the route. The player runs that many fixed 1/60 s gameplay updates using
the benchmark inputs before the first draw. Omit the step to capture the
opening. For repeatable art reviews, use steps 0 (opening), 68, 132, 195,
356 and 515 at matching resolution, lighting and wind settings.

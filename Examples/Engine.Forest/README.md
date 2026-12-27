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
reuse sun depth inside each stabilized region. Press G to restore wind. Try `--voxel`,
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

### Explore the wider forest

Leave the marked trail on foot or fly with F. The 1,024 m square map has
a central 64 m square containing the hand-composed route. A deterministic
generator covers the other 4,080 cells. Two standalone checks exercise it.

```sh
./build/forest/ForestStreamTests --survey
./build/forest/Engine.Forest --expedition --benchmark 600 --record expedition.json
./build/forest/Engine.Forest --expedition --capture canopy.ppm --trail-step 195
```

The CPU survey builds every wilderness cell at **both** levels of detail.
On the Windows Release build it generated 53,040 trees, 5,677,444 ground
cover clumps and 55,809,402 detailed triangles. The peak cell contained
14,835 detailed triangles. Population depends on climate, slope, soil
and proximity to trees. These are whole-map counts. The GPU sees a small
moving subset. `--expedition` flies a 900 m transect at a simulated 90 m/s
above the canopy, reversing after 600 frames. It disables the HUD, amber
and trail particles, so it has its own benchmark name in JSON.

The [streamer](src/Stream.cpp) uses two rolling grids. The outer grid
holds 11 × 11 cells, with one guard ring. A 3 × 3 inner grid adds foliage,
roots and denser branches. Both representations use the same half-metre
terrain lattice and tree positions. The simpler cell remains available
while a replacement is generated. Two Base workers share at most six
outstanding jobs. Each frame publishes up to four pages (3,456,000 bytes) on the graphics
queue. Startup and cuts across multiple cells fill the new view synchronously.
The [geometry clipmap technique](https://developer.nvidia.com/gpugems/gpugems2/part-i-geometric-complexity/chapter-2-terrain-rendering-using-gpu-based-geometry)
informed the rolling cache. Here only vegetation changes resolution.

The `wilderness` object records the fixed vertex and index allocation
(59,313,600 bytes), peak ordinary update bytes, total geometry uploads,
stale jobs and any missing inner cells. It also reports the final active
tree and clump counts and triangle candidates *before* camera culling.
It excludes the static trail and temporary staging. A benchmark fails
on a missing cell inside the guard ring. Normal playback has no visibility
readback. Captures print counts of camera-frustum draws, including whole
wilderness cells. A draw can still be fully occluded.

### Earlier woodland baseline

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

![The Bellwater footbridge on Vulkan, with a lantern above the brook and bronze chimes visible through the trees.](docs/bellwater.jpg)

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
  draws. The [renderer](src/Renderer.cpp) compacts two additional caster
  lists independently of camera visibility so an offscreen tree can
  shade the trail. The 18 m and 88 m square light-space regions move
  in whole texel increments. Filtered shadow comparisons blend through
  their overlap. Both depth maps use `--shadow-size` on each side.
  The pair takes 32 MiB at 2048². See Microsoft's guidance on
  [cascade transitions](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/cascaded-shadow-maps)
  and [stabilizing the projection](https://learn.microsoft.com/en-us/windows/desktop/DxTechArts/common-techniques-to-improve-shadow-depth-maps).
- [Wind](shaders/Inputs.hlsli) uses one byte of each vertex tint for a
  root-to-tip weight. A moving gust reaches the canopy before the grass.
  Walk into the undergrowth or throw a ball to bend nearby plants. The
  first active projectile contributes, and the same deformation applies
  to the shadow and color passes. For background on painting stiffness into vertex colors,
  see [Tiago Sousa's vegetation chapter in GPU Gems 3](https://developer.nvidia.com/gpugems/gpugems3/part-iii-rendering/chapter-16-vegetation-procedural-animation-and-shading-crysis).
- [Material shading](shaders/Forest.ps.hlsl) uses filtered detail normals,
  a GGX sun reflection with correlated Smith visibility, and a diffuse
  lobe weighted by the remaining light. See [Filament's shading equations](https://google.github.io/filament/Filament.md.html).
  Foliage receives an artistic transmission term. Indirect light uses a
  hemispherical sky approximation. The lanterns and active amber crystal
  are local emitters without individual shadows. A quarter-resolution
  separable filter spreads highlights. The [display pass](shaders/Display.ps.hlsl)
  applies depth-based contact shading, sun shaft filtering, spatial edge
  smoothing, bloom and tone mapping before the HUD. There is no history
  buffer or temporal reconstruction.
  The draw path uses ordinary vertex shaders. Native mesh shaders, Hi-Z,
  streamed textures and physical GPU qualification are still in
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

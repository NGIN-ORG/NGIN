# M4.6 forest, renderer and editor review

Start at Kingfisher Bend and follow the river. Walk towards the water
to see the reflections, then look back at the banks for seed heads,
flowering dogwood, young spruce and wet gravel. Press **4** for copper
woods, **5** for a sloping glade, **6** for birches and **7** for a view
above the canopy. **N** changes the light. **R** returns to the trail.

![Birchwood at walking height](../../../Examples/Engine.Forest/docs/birchwood-46.jpg)

## Run on Windows

Use PowerShell 7 from the repository root in an x64 Visual Studio developer
environment with [the build prerequisites](../../contributing/building-ngin.md).
The first command stages the player. The next two commands start separate
views. Close each window to return to the shell.

```powershell
$cli = '.\build\dev\Tools\NGIN.CLI\ngin.exe'
& $cli stage --project Examples/Engine.Forest/Engine.Forest.nginproj --configuration Release --output build/briar46-cli
$forest = '.\build\briar46-cli\stage\bin\Engine.Forest.exe'
& $forest --vulkan --taa --lookout 3
& $forest --d3d12 --taa --camera-route --scene Examples/Engine.Forest/content/kingfisher.scene.json
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Briar
```

The [forest guide](../../../Examples/Engine.Forest/README.md) includes
the complete camera, play and verification options. The close river
camera is a separate scene. The playable game and the native editor
both open the Bell Crossing scene by default when Briar is selected.

## Authoring checks

- **Ctrl+8** opens the landscape layout. Paint a biome, plant an individual
  tree, move it and undo. Clear the surrounding scatter. A planted tree
  stays in the scene until erased. The live preview tests landmark and
  tree triangles at rest, including solid occlusion. Small moving leaves
  can differ from the pick silhouette.
- **Ctrl+6** shows Details. Inspect normals, material colour, distance
  and levels of detail. The lit provider reports cell counts, stream
  transfers, arena size and GPU time. **F8** switches to the cooked mesh
  view, which supports the pass and resource inspector. Its frame capture
  describes the editor graph. The forest provider owns its own graph.
- Drag a panel out of the main window, redock it and press **Ctrl+0** to
  restore the default layout. Try **F5**, **Space**, **F6** and **F5**
  again to play, pause, advance one tick and restore the edit world.
- In the 2D project select a mesh in Assets. Use **B** for unit-grid tile
  painting and Shift to erase. Each stroke is one command. The
  [editor guide](../../../Tools/NGIN.Editor/README.md) covers nested prefab
  links, cross-project links with matching mesh IDs and source preview.
  Source preview is in memory. Saving the scene does not cook assets.

![Briar with the landscape and camera tools](../../../Tools/NGIN.Editor/docs/landscape-46.png)

## Continuity and cost

The terrain covers 1,024 × 1,024 m. The [survey](../../../Examples/Engine.Forest/tests/StreamTests.cpp)
generated 53,040 trees, 5,493,226 grass and fern clumps and 145,528,278
full-detail triangles in the 4,080 wilderness cells. Those triangles are
the sum across the map. Only a moving part of the map is resident.

| Measure | M4.5 | M4.6 |
| --- | ---: | ---: |
| Far plane | 72 m | 176 m |
| Fine vegetation transition | 16–28 m | 23–41 m |
| Fine grid | 5 × 5 | 7 × 7 |
| Canopy grid | 11 × 11 | 13 × 13 |
| Additional horizon grid | None | 25 × 25 |
| Rolling vertices and indices | 120,775,200 B | 350,288,400 B |
| Static and streamed light probes | 90,000 B | 1,534,608 B |
| Ordinary frame upload ceiling | 3,542,400 B | 8,100,000 B |

In the dense test every cell is evaluated six ways, with density 2,
eight hand-placed birches and a separate lowered, wet birch case.
Across 24,576 configurations the maximum triangle counts per page were
35,514 of 37,500 near, 9,727 of 10,400 canopy and 822 of 920 horizon.
The player prewarms the view at startup and after large teleports.
Those operations can pause the game and sit outside the ordinary upload limit.

Two pairs of cold Vulkan captures repeat the
[M4.5 protocol](m45-review.md#streaming-and-visual-stability). Each
pair moves the camera 0.2 mm across one cell edge with the wind stopped.
The table counts pixels with a grayscale absolute RGB difference of at
least 20 out of 255 at 960 × 540.

| Crossing | M4 | M4.5 | M4.6 |
| --- | ---: | ---: | ---: |
| X = 144, Z = −109 | 28,846 | 624 | 591 |
| X = −136, Z = 256 | 14,588 | 1,169 | 1,179 |

The second crossing changed ten more pixels than M4.5. Both are below
0.23% of the frame. The test checks two cold-load boundaries. It does
not measure every distance transition or shimmer in motion. Watch
especially for the overlap between full trees and horizon shapes from
53 to 84 m. Reflections also fade to a procedural fallback where the
reflected object leaves the screen. The mountain silhouettes are sky shading.

## Rendering foundations

The [graphics contracts](../../guides/ngin-graphics.md) now include
texture residency budgets and table snapshots. The streaming fixture
addresses 16,384 logical slots through four descriptors. The
[material cooker](../../guides/ngin-assets.md) validates physical
parameters and channel use. Textured 3D surfaces sample normal and packed
occlusion, roughness and metal maps with semantic mip filtering.
Material parameters are authored in the source files. The editor shows
the values and previews source changes.

The [live compiler](../../guides/ngin-live-shaders.md) tracks includes
and retains the last valid revision. Start the regular cooked 3D
workspace with `-ShaderPath .\Packages\NGIN.Renderer.3D\shaders\Surface.ps.hlsl`
to try this. The Briar plugin uses bundled forest shaders.

The forest bins 32 local lights in 16 logarithmic depth slices. Both
indexed draws and native mesh shaders use the same light mask. The
GPU check compares the first and last light in isolation. The separate
[forward and deferred comparison](../../../Examples/Hello.Graphics/README.md#compare-forward-and-deferred-frames)
used 8,192 conifers at 1440p. Forward lighting was faster in the two
coverage cases on each API and used 56.25 MiB of transient payload
versus 70.31 MiB. Both paths matched coverage with a maximum RGB8
difference of one. This isolates opaque geometry and lighting. The
interactive forest retains forward shading.

Design references include Guerrilla's
[procedural placement](https://www.guerrilla-games.com/read/gpu-based-procedural-placement-in-horizon-zero-dawn),
[virtual botany in GPU Gems 2](https://developer.nvidia.com/gpugems/gpugems2/part-i-geometric-complexity/chapter-1-toward-photorealism-virtual-botany),
[clustered shading](https://diglib.eg.org/items/6342d4d6-5220-4376-a5c6-a153058f4a3c)
and [screen-space ray tracing](https://www.jcgt.org/published/0003/04/04/).
The river implementation uses bounded growing steps and four refinements.

## Windows performance

The [14 Windows records](m46-win-4080.json) use a GeForce RTX 4080,
driver 617.42, Release Clang 22.1.8, indexed geometry, daylight, wind,
2048² sun maps and native-resolution TAA. Each table entry is one run
of 600 successful presents after 30 warmup frames with validation off
and VSync requested off. These are host present intervals. The desktop
compositor and other work on the machine can affect the measurements.
The trail has a HUD. The 900 m flight has no HUD or pickups.

| API | Resolution | Trail fps | Trail p95 ms | Flight fps | Flight p95 ms |
| --- | --- | ---: | ---: | ---: | ---: |
| Vulkan | 1280 × 720 | 471.5 | 2.85 | — | — |
| D3D12 | 1280 × 720 | 447.3 | 2.98 | — | — |
| Vulkan | 1920 × 1080 | 314.9 | 4.10 | — | — |
| D3D12 | 1920 × 1080 | 313.4 | 4.18 | — | — |
| Vulkan | 2560 × 1440 | 229.0 | 5.20 | 214.2 | 5.80 |
| D3D12 | 2560 × 1440 | 224.2 | 5.32 | 218.1 | 5.90 |
| Vulkan | 3840 × 2160 | 132.2 | 9.22 | 137.5 | 8.52 |
| D3D12 | 3840 × 2160 | 128.0 | 9.26 | 127.1 | 9.43 |

At 1440p the M4.5 TAA trail measured 329.2 fps on Vulkan and 309.3 on
D3D12. The larger working set and new shading cost about 30% and 28%
of those rates. The M4.5 flight used spatial filtering. The slowest
interval in this set was 20.73 ms on the 1080p D3D12 trail. The four
full flights all reported zero missing inner cells. Peak ordinary
transfer reached 8,097,336 bytes.

Separate 300-frame 1440p flight measurements with GPU timestamps place
the largest cost in the Grove geometry and lighting pass, averaging
2.96 ms Vulkan and 3.07 ms D3D12. The reflection pass averaged 0.076 ms
and 0.092 ms respectively across that flight. Its cost varies with the
visible water area. To reproduce a pair of runs, use the staged player
above and change the API and extent as needed.

```powershell
& $forest --vulkan --width 2560 --height 1440 --taa --benchmark 600 --record trail.json
& $forest --vulkan --width 2560 --height 1440 --taa --expedition --benchmark 600 --record flight.json
& $forest --vulkan --width 2560 --height 1440 --taa --expedition --benchmark 300 --gpu-timings --record passes.json
```

## Verification boundaries

The native Windows suite passed 46 forest, engine and platform checks.
The graphics suite passed 34 checks and the editor passed 24, including
shader rejection, docking and preview cases. Focused assets, shader
compiler, renderer, scene, world and editor session suites also passed.
All 67 CLI cases passed using a process-local temporary directory at
`%LOCALAPPDATA%\NGIN\Temp`. The CMake fixture needs a location that
can run its compiled test and the standalone-project fixture needs a
directory outside any enclosing NGIN workspace.
On both Vulkan and D3D12 the staged forest at 960 × 540 with validation,
mesh shaders, Hi-Z, TAA and offscreen scRGB matched full geometry and
reported zero cut, history reset and first-to-last lamp differences.
The editor restored its viewport after play and project switches. Each
native docking run presented seven floating-window frames and redocked
the panels. The Windows Vulkan checks used the Khronos validation layer
with the Overwolf overlay disabled for the test process.

This pass covers one Windows GPU. Physical HDR output, mixed-DPI
monitor transitions, other GPU families, Linux, WSL and OpenGL remain
unverified in this review. Visual sign-off, long-running performance,
distribution and crash recovery remain separate work.

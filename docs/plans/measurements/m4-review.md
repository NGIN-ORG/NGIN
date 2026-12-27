# M4 development review

This checkpoint covers the playable forest, authoring, GPU visibility,
the 2D game and mixed rendering. It records which experiments to keep
enabled. It does not certify the M5 release matrix.

## Reproduce the review

Use the [native prerequisites](../../contributing/building-ngin.md) and a
current workspace CLI. These PowerShell commands start from the repository root.
Use the x64 developer shell for the initial build.

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Briar
$cli = '.\build\dev\Tools\NGIN.CLI\ngin.exe'
& $cli stage --project Examples/Engine.Forest/Engine.Forest.nginproj --configuration Release --output build/briar-route-cli
$forest = '.\build\briar-route-cli\stage\bin\Engine.Forest.exe'
& $forest --camera-route --scene Examples/Engine.Forest/content/briar.scene.json
& $forest --vulkan --mesh --hiz --taa --hdr --validation --verify --width 960 --height 540
& $forest --d3d12 --expedition --benchmark 600 --record build/expedition.json
```

Open [the editor guide](../../../Tools/NGIN.Editor/README.md) for panel
shortcuts, drag targets and the save location. The [research notes](../../guides/ngin-editor-design.md)
explain layout choices. Try tearing off Scene and Inspector, dragging a tab
back, maximizing the group and reopening the workspace. Ctrl+0 resets the
layout. Ctrl+6 shows GPU decisions and Ctrl+7 opens the landscape tools.

The preview uses a smaller cooked cutout and the ECS movement system.
The [forest player](../../../Examples/Engine.Forest/README.md#edit-the-bell-crossing)
uses the same scene file, integrates the brush field with terrain and
collision, and builds its own procedural detail. The camera strip and the
player share ten keys over 10.5 seconds. Review the path into the gate,
crossing and bright chimes at ticks 0, 180, 345, 508 and 600. Export frames
with [the sequence command](../../../Examples/Engine.Forest/README.md#play-a-camera-track).
In the comparison, probes darkened the foliage under the bridge approach
and preserved the contrast of the lanterns. Small distant leaves still
shimmer in motion. The bright moving surfaces merit another review before
using a temporal filter by default.

![Lantern gate on the wooded path](../../../Examples/Engine.Forest/docs/briar.jpg)

## Default trail on the RTX 4080

The [24 raw runs](m4-trail.json) use the CLI-staged Release build with the
landmark tint changes in `c577f9d`. The CLI build did not embed a configuration
label, so that field is null. Assertions were off. The machine ran Windows,
clang-cl 22.1.8 and NVIDIA 617.42. The command below uses native resolution,
indexed geometry, two 2048² sun maps, light probes, wind, daytime, HUD and
SDR. Validation, tracing, GPU timestamps and requested vsync were off.
Repeat with each resolution and API three times. For each profile take
the median of three averages, the median of three p95s and the largest
single interval. Each launch discards 30 presents then measures 600.
These are host intervals between successful presents. They include
presentation stalls and do not measure display refresh or input latency.

```powershell
& $forest --vulkan --width 2560 --height 1440 --shadow-size 2048 --benchmark 600 --record build/trail.json
```

| API | Pixels | Presents/s | p95 ms | Worst ms |
| --- | ---: | ---: | ---: | ---: |
| Vulkan | 1280 × 720 | 929.2 | 1.609 | 3.592 |
| D3D12 | 1280 × 720 | 839.9 | 2.219 | 4.356 |
| Vulkan | 1920 × 1080 | 644.3 | 2.216 | 3.527 |
| D3D12 | 1920 × 1080 | 592.2 | 2.431 | 5.874 |
| Vulkan | 2560 × 1440 | 492.5 | 2.738 | 3.508 |
| D3D12 | 2560 × 1440 | 441.0 | 3.025 | 4.600 |
| Vulkan | 3840 × 2160 | 275.1 | 4.415 | 10.829 |
| D3D12 | 3840 × 2160 | 260.9 | 4.660 | 12.711 |

All 14,400 measured intervals were below the proposed 16.67 ms frame
budget. These short runs cover the central trail with its outer cells
already resident. Use the expedition and its streaming counters to
evaluate moving between cells.

## Decisions for the reference profile

| Feature | Decision and evidence |
| --- | --- |
| Indexed and native mesh | Use indexed indirect by default. Mesh dispatch reduced the color-pass cost and had lower end-to-end throughput on both APIs in the [paired geometry runs](../../../Examples/Engine.Forest/docs/briar-benchmarks.json). Keep `--mesh` for comparison. [Cooked meshlet LOD](../../guides/ngin-renderer.md) uses indexed bins. The procedural player has its own wind-weighted packets. |
| Current-frame depth | Keep [Hi-Z](../../../Packages/NGIN.Renderer.Visibility/README.md) optional. Conservative tests rejected 105 forest and 152 voxel groups with zero differing pixels at 960×540. The [additional passes](../../../Examples/Engine.Forest/docs/hiz-benchmarks.json) cost more than they saved at 1440p. |
| Geometry streaming | Enable the rolling grids. The [full survey and transect](../../../Examples/Engine.Forest/README.md#explore-the-wider-forest) cover 1,024 m per side with 53,040 trees and 5,677,444 ground-cover clumps across the generated map. The 900 m flight reported zero inner misses. The 59,313,600-byte arena excludes core geometry and staging. Ordinary updates allow four pages and 3,456,000 bytes. Large cuts can block. |
| Local indirect light | Enable the 90,000-byte [probe field](../../../Examples/Engine.Forest/docs/probe-benchmarks.json) along the route. It fades to sky lighting outside the grid. Keep voxel rebakes opt-in because of the load-time cost. |
| Virtual texturing | Keep experimental. The [paged fixture](../../../Examples/Hello.Graphics/README.md#measure-virtual-terrain-and-paged-shadows) tracked the route's XZ coordinates. Its combined pages and table used 2,229,260 logical bytes versus 33,554,432 resident. In the wide view 36,594 pixels needed the coarse fallback. Demand was estimated on the CPU. |
| Virtual shadows | Keep experimental. Exact filtering across page boundaries and lower raster time in the same fixture warrant more testing. The two precomputed wind poses and page requests omit the cost of continuously moving foliage. |
| Hardware ray queries | Keep experimental. [DXR 1.1 inline rays](../../../Examples/Hello.Graphics/README.md#measure-inline-ray-shadows) matched CPU shadow masks for 961 opaque conifers. Refitting and tracing took 89.09 µs versus 279.04 µs rebuilding and tracing. These costs exclude deformation and upload. Full-scene indirect illumination, reflections and denoising remain unqualified. |
| Temporal filtering | Use spatial filtering. [Motion and history](../../../Examples/Engine.Forest/docs/temporal-benchmarks.json) increased cost at 1440p and 4K. `--taa` is a native-resolution experiment. Particles and water glints lack independent motion. Temporal upscaling remains open. |
| HDR | Default to SDR. [scRGB](../../../Examples/Engine.Forest/README.md#hdr-display-experiment) passed FP16 readback and native SDR fallback on both APIs. The display reported HDR inactive. Physical output, brightness and color remain unverified. |

The geometry, occlusion and temporal comparisons predate default light probes.
Use the settings in their records for like-for-like comparisons.

## Products and checks

- [Headless replay](../../../Examples/Engine.Replay/README.md) matched 600 ticks
  across two independent ECS worlds. The CLI graphs for the 2D and 3D players
  exclude editor and UI packages. Their reports agreed with editor poses,
  mesh and texture revisions, 64-bit IDs, tint and opacity.
- [Mosslight](../../../Examples/Engine.Woodland/README.md) recorded ten moths
  in 1,139 ticks with no falls. Its 100,000-sprite workload recorded two
  versus 391 draws. Atlas validation replaced one page eight times.
  Level painting belongs to the game. Sound playback uses Windows WinMM.
  Physical controller and audio listening checks remain open.
- [Mosslight Island](../../../Examples/Engine.Mixed/README.md) combines both
  pipelines, replaces one camera's lighting with normals and adds outlines.
  The views share scene assets and have separate logical depth targets.
- Native and WSL checks covered editor input, save conflicts, play and stop,
  docking, malformed layouts, a multi-cell brush undo, detached camera playback,
  asset reload during play, GPU timestamps and a frozen-frustum test.
  Hardware used Windows Vulkan and D3D12. WSL used software Vulkan and,
  for supported products, Mesa GLX. Physical multi-monitor DPI transitions
  and additional GPU vendors still need direct testing.
- The final forest suite passed 40 of 40 tests on each platform.
  The editor passed 13 tests on Windows and nine on WSL, including
  presenting to two native windows and docking the viewport again.
  The scene players passed 12 tests on each platform.
- A separate validated Windows Vulkan run of the staged editor on Briar
  measured a 9.39 ms p95 over 60 position edits through offscreen GPU
  completion. This excludes the display. After 30 ticks in play mode the
  test found 8,241 changed viewport pixels, then recovered the exact
  initial image after stopping. Switching through all three projects
  restored the original viewport as well.
- `ngin.workflow` built and Hello.Native and Hello.Hosted validated. The
  Windows CLI suite passed 65 of 66 cases. Defender event 1121 identified
  ASR rule `01443614-CD74-433A-B99E-2ECDC07BFC25` blocking the transient
  MathTests.exe in the CMake fixture. No security setting was changed.

## Remaining roadmap work

The prototype covers the M4 route and feature decisions. Several broader
contracts remain open. G1 still needs full compressed and sRGB sampling,
sampler LOD and anisotropy, storage images, multiple render targets and
graph-level buffer ranges. G2's alternative full-frame lighting benchmark
and G3–G4 hardware occupancy and bandwidth studies are outstanding. The
editor reloads validated packs, while live shader editing and linked prefab
overrides remain open. The landscape panel previews density samples and
authored origins. It does not run the full terrain generator in the UI.
The current art direction and moving sequence still need visual approval.
The M5 distribution and recovery work has not started.

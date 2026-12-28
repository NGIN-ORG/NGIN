# M4.5 forest and editor review

Start at Kingfisher Bend. Walk the bank, turn toward the birches and
cross the stream. **4** moves to Copper Hollow, **5** to Fern Ridge,
**6** to Birchwood and **7** above the canopy. **R** returns to the
crystal trail. **N** changes the light, **G** controls wind and **M**
mutes the environmental audio.

![Autumn ground cover at Copper Hollow](../../../Examples/Engine.Forest/docs/copper-hollow.jpg)

## Run the review

Use the repository root and an x64 developer PowerShell with the
[build prerequisites](../../contributing/building-ngin.md). Use the CLI
from this checkout. The Linux plugin needs the position-independent
archives produced by the updated CMake adapter.

```powershell
$cli = '.\build\dev\Tools\NGIN.CLI\ngin.exe'
& $cli stage --project Examples/Engine.Forest/Engine.Forest.nginproj --configuration Release --output build/briar45-cli
$forest = '.\build\briar45-cli\stage\bin\Engine.Forest.exe'
& $forest --lookout 3 --taa
& $forest --camera-route --taa --scene Examples/Engine.Forest/content/kingfisher.scene.json
& $forest --camera-route --taa --scene Examples/Engine.Forest/content/briar.scene.json
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Briar
```

The [river track](../../../Examples/Engine.Forest/content/kingfisher.scene.json)
crosses the 192 m boundary near tick 256. To capture the eight-second
pass, add `--sequence bend --frames 161 --width 960 --height 540` and
use a new or empty output directory. Review the PPM frames at 20 fps.
The [full trail](../../../Examples/Engine.Forest/content/briar.scene.json)
uses 211 frames at the same rate.

## What to check in the editor

Launch again with `-NoBuild -Scene Briar`. Drag the moss gate. Its lamps
follow in the lit viewport. Press Escape during a drag to cancel. Press
**F8** to inspect the editing mesh and **Ctrl+8** to work on terrain.
The scene brush commits on release. Undo, redo and save use the same
document. Reload the player with the explicit scene path above to see
saved changes. The default player reads its staged copy.

The [preview provider](../../../Tools/NGIN.Editor/docs/scene-preview.md)
shares the GPU target with the docked scene panel. It updates landmark
vertices and bounds in place. Terrain edits and changes in vertex count
require a rebuild. The preview bakes static woodland bounce. Player
simulation effects and audio stay in the standalone executable.

Use **Ctrl+F** to search hierarchy or meshes, **Ctrl+Shift+D** for a
linked subtree and the colour swatch for a reversible material tint.
For projects with asset inputs in their composition snapshot,
**Ctrl+Shift+R** previews those sources in memory. **Ctrl+R** restores
the cooked pack. See the [editor guide](../../../Tools/NGIN.Editor/README.md)
for layout recall and linked overrides.

## Streaming and visual stability

The outer 11 × 11 grid retains terrain and tree silhouettes. The inner
5 × 5 grid adds branches, flowers, grass and insects. Small geometry
contracts toward its own attachment over staggered distances from 16 to
28 m. The 32 m minimum reach of the inner grid leaves room for streaming.
The same foliage masks govern colour, sun shadows and motion. The
[forest guide](../../../Examples/Engine.Forest/README.md) describes the
two generated material tiles, mask filtering, probe volume and wind.

The Windows survey counted 53,040 trees, 5,493,226 clumps and 100,031,992
triangles across 4,080 wilderness cells at full detail. The equivalent
Linux run differed by two clumps and eight triangles. These are generated
totals across a kilometre square. The rolling vertex and index allocation
is 120,775,200 bytes. The survey peaked at 6,343 base triangles and
21,557 additional triangles in a cell, below 6,800 and 24,600 respectively.

Two fixed camera pairs straddle boundaries. Each image starts a fresh
Windows Vulkan process at 960 × 540 with `--still-air --camera-route`,
pitch −0.07 and vertical field of view 1.1 radians. The comparison counts
pixels where the greyscale value of the absolute RGB difference reaches
20 out of 255. Each pair uses a translation of 0.0002 m with all other
settings fixed. These camera heights are held constant across revisions.

| Position and yaw | M4 changed pixels | M4.5 changed pixels | Reduction |
| --- | ---: | ---: | ---: |
| X 144 ± 0.0001, Y 6.56986, Z −109, yaw 1.57 | 28,846 | 624 | 97.8% |
| X −136, Y 6.71627, Z 256 ± 0.0001, yaw 2.7 | 14,588 | 1,169 | 92.0% |

These probes catch large discontinuities at two locations. Fine edges,
shadow sampling and newly visible pixels still vary. The built-in
`--verify` test separately compares cold stream loads at terrain-relative
eye height using summed absolute RGB error.

![View above the canopy at Crow Flight](../../../Examples/Engine.Forest/docs/crow-flight.jpg)

## Performance sample

Windows Release, Clang 22.1.8, GeForce RTX 4080, NVIDIA 617.42. Each
number uses 600 successful presents after 30 warmup frames, VSync
requested off, 2048² sun maps, wind and daylight, indexed geometry and
validation off. Each entry is one run. Reported rates measure host
present intervals. The desktop compositor can affect them.

| API and resolution | Trail fps | Trail p95 ms | TAA trail fps | TAA p95 ms | Flight fps | Flight p95 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan 2560 × 1440 | 347.1 | 3.692 | 329.2 | 3.661 | 407.2 | 3.100 |
| D3D12 2560 × 1440 | 341.3 | 3.557 | 309.3 | 3.987 | 384.2 | 3.364 |
| Vulkan 3840 × 2160 | 210.6 | 5.588 | 194.2 | 6.013 | 250.9 | 4.591 |
| D3D12 3840 × 2160 | 198.2 | 5.973 | 181.2 | 6.456 | 233.0 | 5.058 |

```powershell
& $forest --vulkan --width 2560 --height 1440 --benchmark 600 --record trail.json
& $forest --vulkan --width 2560 --height 1440 --benchmark 600 --taa --record temporal.json
& $forest --vulkan --width 2560 --height 1440 --benchmark 600 --expedition --record flight.json
& $forest --vulkan --width 2560 --height 1440 --benchmark 300 --taa --gpu-timings --record passes.json
```

All four 900 m flight runs reported zero missing inner cells. The largest
ordinary update was 3,540,672 bytes against a limit of 3,542,400. The new
temporal path writes motion, depth information and radiance in one geometry
pass. An exploratory 360-frame Vulkan 1440p comparison measured 305.1 fps
with separate passes and 328.8 fps combined. Separate 300-frame timestamp
runs measured mean combined geometry costs of 1.888 ms Vulkan and 2.093 ms
D3D12. Temporal resolve averaged 0.153 and 0.155 ms respectively.

## Scope of verification

The [graphics contracts](../../guides/ngin-graphics.md) now cover mip
ranges, sRGB and block compression, anisotropy, typed storage images,
read-only depth, multiple colour targets and indirect compute dispatch.
Graph tests cover transient buffers, disjoint copy ranges and history
imports. All 43 forest tests passed on Windows and all 43 passed on WSL
with Mesa's shader cache disabled. The native graphics suites passed 30 checks on Windows and 22
on WSL. The editor passed 19 and 13 respectively. The Windows CLI suite
passed 67 cases. Vulkan and D3D12 both matched full geometry and returned
zero temporal reset and cut differences in the 960 × 540 mesh, Hi-Z,
TAA and FP16 verification. Real preview docking exercised both Windows APIs.
The editor recovered the initial image after 30 play ticks and project
switches. WSL used software Vulkan and Mesa OpenGL over D3D12 for forest
tests. The Linux lit editor preview ran on software Vulkan.

Visual approval remains open. Water reflections and the mountain skyline
are procedural approximations. The probe volume is local to the authored
trail. The camera far plane remains 72 m. Physical HDR, mixed-DPI monitor
transitions, audible endpoint quality and other physical GPU families
still need review. The larger roadmap still includes scalable descriptor
tables, an alternate lighting benchmark and live shader authoring.
Distribution, crash recovery and release qualification belong to M5.

# Alder Reach and River Tarn

Start with [River Tarn](#river-tarn) for the M7 lighting flight. Launch
without a shot for the playable M6 course.

Walk through a small, enclosed meadow to survey post 06. Lift the wooden
gate and jump over the fallen alder. Watch the window title for the next
action. The [M6 journal](../../docs/journal/m6.md) shows the route, the
authoring tools and the first pass at the same lighting.

## Run on Windows

Use PowerShell 7 from the repository root with the [native CLI and
Windows build prerequisites](../../docs/contributing/building-ngin.md).
The committed [tree kit](content/README.md) is ready to use. No authoring
software or download is required to generate trees during launch.

```powershell
$ngin = '.\build\dev\Tools\NGIN.CLI\ngin.exe'
$env:CC = 'clang-cl'
$env:CXX = 'clang-cl'
$env:CMAKE_GENERATOR = 'Ninja'
& $ngin stage --project Examples/Engine.Meadow/Engine.Meadow.nginproj --configuration Release --output build/players/Engine.Meadow
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
& $game --d3d12
```

Keep the output path shown above. The authored Stage rules name the pack
there. The whole `stage` directory travels together, including notices.
Choose `--vulkan` for the other backend. The default 1600 × 900 window
uses a 2048² directional shadow map. Try `--supersample` to render twice
the output width and height, then resolve four samples per pixel.

| Action | Standalone player | Native editor with Meadow.Preview |
| --- | --- | --- |
| Walk and look | WASD, arrows or right drag to look | WASD, arrows |
| Open gate and jump | E, then J or Space | E, then J |
| Restart | R | F5 twice while playing |
| Save and restore | F5, F9 | Stop play to return to the edit session |
| Pause and step | — | Space, F6 |
| Stop | Esc | F5 |

Player saves default to `alder.save` in the working directory. Supply
`--save path` for a different file. Save version 2 records the character's
motion, the lift in progress, clock and objective. Loading a v1 latch
flag starts the character at the entry with that gate state.

## River Tarn

After staging the game above, try the [M7 views](../../docs/journal/m7.md).

```powershell
& $game --d3d12 --shot flight --width 2560 --height 1440 --quality 2
& $game --vulkan --shot river
& $game --d3d12 --shot ravine --elevation 9 --azimuth 167 --wetness 0.6 --exposure 1.65 --quality 2
& $game --vulkan --shot ridge --cloud 0.94 --fog 1.8 --wetness 0.8
& $game --d3d12 --shot flight --benchmark 360 --width 2560 --height 1440
```

The 18-second flight climbs out of shade, circles the river and lands,
then reverses. Take over with WASD, arrows or right drag. **Q / E** move
down and up, **Shift** moves faster, **G** follows the ground or resumes
flight and **R** resets the camera. Start manually from `shade`, `ravine`,
`river` or `ridge`. Ground mode follows height and the waterline without
obstacle collision. The 256 m square and fixed outer hills are a rendering
study, separate from the playable document and save file.

| Player option | Range and default | What to look for |
| --- | --- | --- |
| `--azimuth`, `--elevation` | −360…360° from +Z towards +X, 2…88° up. Defaults 119°, 46° | Direction of light on foliage and the river |
| `--intensity`, `--exposure` | 0.1…4 and 0.1…6, both 1 | Light strength and fixed camera response |
| `--cloud`, `--fog`, `--wetness` | 0…1, 0…3, 0…1. Defaults 0.48, 1, 0 | Cloud cover, valley mist and glancing highlights |
| `--wind` | 0…5, default 1 | Freeze foliage and cloud motion at 0. Water continues to flow. |
| `--quality` | 0, 1 (default), 2 | Thin cloud slice with no bank mirror, balanced volumes, finer volumes and reflections |
| `--shadows` | `cached` (default), `live`, `proxy` | Update the wide map after 0.125 s of wind, redraw every frame, or redraw with simplified casters. Close shadows always update. |
| `--no-reflections` | Flag | Skip the extra mirrored bank pass and keep the reflected sky |
| `--no-cull` | Flag | Submit all static landscape regions as a reference. Tree instance culling still applies. |
| `--progress`, `--time` | 0…1 and 0…86400 seconds, both 0 | Set the flight pose and animation clock independently for captures |

Use `--capture build/flight.ppm --shot flight --progress 0.53 --time 9.54`
to sample a single point. The benchmark traverses the entire path in a
fixed number of frames. Run the [weather checks](tests/Weather.py) with
`python -I Examples/Engine.Meadow/tests/Weather.py d3d12`, then repeat
with `vulkan`. They require a staged player and hardware validation layers.

To keep a motion reference, use `--film FPS` with `--shot flight` and
`--capture`. It writes 18 seconds of consecutive binary P6 frames in
one file. The fixed step is independent of render speed. At 30 fps
the following command writes 540 frames, about 1.49 GB. Choose an
output file that can be overwritten. Use a single capture without
`--film` for `--progress` and `--verify`.

```powershell
& $game --d3d12 --shot flight --width 1280 --height 720 --quality 2 --supersample --film 30 --capture build/tarn.ppm
```

The [review clip](../../docs/journal/m7/river-tarn.mp4) encodes those
frames to H.264. Compare fine leaves in the original player when checking
motion. Compression loses detail.

## Play the same document in the editor

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Meadow -Api d3d12
```

With the live Alder Reach provider, press F1 and search for **Weather**.
Choose Midday, Last light or After rain. The [command host](../../docs/guides/ngin-editor-automation.md)
also exposes the nine lighting controls from azimuth through quality,
using the same names without the dashes. These preview settings do not
modify the document. River Tarn's cameras are in the standalone player.

Use **F5** for play. The game reads the current scene and live collision
recipes on play entry. Stop to discard simulated changes. To record just
the raised gate, select **Latch gate**, pause and use **Keep Pose**.
**F8** compares the detailed rendering with the small edit meshes.
Reopen with `-NoBuild` after staging. `-Lightweight` omits the native
extension and provides generic object movement only.

[Edit the gate's material graph and collision](../../docs/guides/ngin-editor-assets.md).
Try changing bark roughness on mesh 101 and pressing **Ctrl+Shift+R**
to reimport the proxy sources while retaining the override. Asset Save
writes recipes beside the scene. Bake produces an ordinary pack and
matching collision files for a standalone test. For a scene with exported
overrides, run the following from the repository root.

```powershell
$scene = 'Examples/Engine.Meadow/content/kit/alder.scene.json'
& $game --d3d12 --scene $scene --pack "$scene.baked.ngap"
```

Keep exported `.ngcl` files beside that scene and paired with the exact
baked mesh revision. The editor uses live recipes, independent of older
exports. Mesh 109 moves, so it requires a primitive or convex proxy.
Object IDs 1, 4 and 5 are the gate, log and survey target. Keep their
identities when editing this course.

## Verify the route

```powershell
& $ngin stage --project Examples/Engine.Meadow/Meadow.Replay.nginproj --configuration Release --output build/players/Meadow.Replay
.\build\players\Meadow.Replay\stage\bin\Meadow.Replay.exe --headless
& $game --d3d12 --replay
& $game --vulkan --verify --shot crown --supersample --capture build/crown.ppm
& $game --d3d12 --benchmark 240 --width 2560 --height 1440
```

The drawn replay advances one fixed tick per presented frame. To examine
the gate, add `--frames 175 --capture build/lift.ppm` to the replay.
Use `--shot meadow`, `edge`, `flowers`, `crown` or `marker` for fixed views.
`--verify` checks repeatability, a small camera shift and moving foliage.
The benchmark follows the authored camera keys, with eight warm-up frames.
See [the measurements](../../docs/plans/measurements/m6-review.md).

After staging the replay and running the editor launcher without
`-NoBuild`, run `python -I Examples/Engine.Meadow/tests/Parity.py`.
It opens a temporary copy in a live editor on Windows, drives the
[command host](../../docs/guides/ngin-editor-automation.md), checks
the simulated eye and win state, keeps and undoes a pose and verifies
a live collider change. The standalone command host uses generic play.
The separate replay executable needs neither a window nor a GPU.

## What the projects share

| Boundary | Shared with Briar | Owned by Alder Reach |
| --- | --- | --- |
| Authoring | Scene document, stable IDs, pack access, transforms, tint and editor command host | [Course and proxy sources](content/kit), [offline tree cook](content/README.md) and game roles |
| Simulation | World snapshots, fixed clock and platform input | [Game](src/Game.cpp), capsule queries, gate state and save file |
| Presentation | Graphics interfaces, shader bundles and editor [provider contract](../../Tools/NGIN.Editor/docs/scene-preview.md) | [Renderer](src/Renderer.cpp), shaders, ground, foliage, [preview module](preview/Preview.cpp) and camera |

The three manifests produce two executables and a plugin. Only the plugin
references NGIN.Editor. The full-detail pass takes transforms, object tint,
base colour, alpha, emission, metallic, roughness, normal strength and
cutoff from the effective pack and scene. It uses its own dense geometry
and maps. Check pivot, UV, map and template changes against the **F8**
proxy. Editing these does not regenerate the private models. The mesh
page's LOD and triangle counts describe the cooked proxy. The backdrop
uses fixed vegetation. The two scenes share a moving sky and wind clock.
Neither streams a large world or simulates a meteorological system.

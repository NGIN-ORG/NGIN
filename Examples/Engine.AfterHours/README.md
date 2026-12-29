# After Hours

A radio repair shop after closing. Follow the soldering bench into a dark storeroom,
then look back through a rain-streaked shop window. The [M8.9 journal](../../docs/journal/m89.md)
records the lighting experiments. The example uses its own player and a native
[preview provider](preview/Preview.cpp). Neither runtime depends on the editor.

## Walk through the shop

In the Windows kit, extract everything to a writable folder and run
**2 - Guided tour.cmd**. The first frame loads about 1.5 GiB of cooked data.
Use a GPU with inline ray queries for the complete demonstration. Without
ray queries the room still has direct lights, shadows, fog, planar glass
reflections, screen reflections and the display transform.

From a staged checkout, run these from the repository root in PowerShell.

```powershell
$shop = 'build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
& $shop --showcase
& $shop --shot 455 --supersample
& $shop --shot 785 --door
& $shop --shot 1100 --backend vulkan
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene AfterHours -Api d3d12 -NoBuild
```

| Input | Effect |
| --- | --- |
| Right mouse and WASD, Q/E, Shift | Look, fly, descend or climb, move faster |
| T, R | Start or pause the camera route, reset to launch settings |
| O, L | Roll the shutter, move the inspection cart |
| 1 through 5 | Sign, work lights, emergency strip, inspection lamp, street and window |
| Tab, Shift+Tab, Space | Select next or previous light, toggle the selected light shown in the title bar |
| M, B | Emergency circuit only, blackout. Toggle again to restore normal power |
| F3, Escape | Cycle frame diagnostics, quit |

The plain player opens at the entrance. **T** runs the camera independently
of lighting. Launch with `--showcase` for the timed shutter, moving lamp,
sign and mains cues. The camera route lasts 1,360 ticks at 60 Hz. The
controls support free inspection, including travel through walls.

In the editor, choose **Window > Lights**. Switch a circuit, open the door,
change the colour or aim of light 5, compare direct lighting with GI, undo
and save. Use the scene-wide display panel for AgX, manual or automatic
exposure and bloom. See [commands](../../docs/guides/ngin-editor-commands.md)
and [live pairing](../../docs/guides/ngin-editor-automation.md). The editor
launcher opens the source document. The player reads the staged copy unless
given `--scene Examples/Engine.AfterHours/content/after-hours.scene.json`.
Both launchers in the review kit use its own copy.

The room layout and fixture associations are fixed in [Shop.cpp](src/Shop.cpp).
The editable document owns the camera, light records, shutter lift and grade.
The kit swatch is a small stock asset pack for the generic editor. To see the
full room use the lit provider. The lightweight viewport only has the shutter node.

## Build on Windows

Run the [asset cook](tools/README.md) once. All downloads have source URLs,
sizes, checksums and [credits](content/source/NOTICE.txt). The stage needs
the full 42-file cook in `build/m89/assets`. The three Tilt Neon signs are
already tracked. Building and running the player requires neither Blender
nor a network connection after cooking.

Use a Visual Studio developer PowerShell with the [native CLI](../../docs/contributing/building-ngin.md),
Ninja, clang-cl and the shader toolchain set up. The full editor launcher
prepares the workspace, player, plugin and editor together. Repeat launches
can use `-NoBuild`. For just the player use the first three lines.

```powershell
$env:CC = $env:CXX = 'clang-cl'
$ngin = './build/dev/Tools/NGIN.CLI/ngin.exe'
& $ngin stage --project Examples/Engine.AfterHours/Engine.AfterHours.nginproj --configuration Release --output build/players/Engine.AfterHours
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene AfterHours -Api d3d12
```

After staging, `python -B Examples/Engine.AfterHours/tools/Review.py` assembles
a standalone Windows directory and ZIP in `build/m89`. It refuses to overwrite
an existing kit. The kit shares one copy of the scanned materials between
the player and plugin.

## Repeat a comparison

| Option | Meaning |
| --- | --- |
| `--backend d3d12` or `--backend vulkan`, `--validation` | Select the device and optional debug validation |
| `--shot N`, `--tour`, `--showcase` | Pick a tick, run the camera path, run camera plus lighting cues |
| `--door`, `--lamp X`, `--off N`, `--emergency`, `--blackout` | Set initial shutter, cart X coordinate, disabled circuit or power state |
| `--shadows 0..8`, `--bounce 0..8` | Independent limits on shadowed lights and light sources evaluated at probe hits |
| `--gi off`, `--gi cached`, `--gi reference` | Disable diffuse bounce or use 64 / 512 directions per sample. Reference shares the same spatial approximation |
| `--no-glass`, `--no-fog`, `--no-reflections` | Isolate transparency, scattering, or the planar, screen and probe reflections. Direct highlights remain |
| `--stress 32`, `--stress 128`, `--stress 512` | Replace room lights with a camera-relative test grid. Add `--overlap` for maximum overlap or `--brute` for exhaustive shading |
| `--width W --height H`, `--supersample` | Output size and optional four spatial samples per pixel before exposure |
| `--frames N`, `--capture image.ppm`, `--linear image.rgba16f` | Last frame of a fixed-step run. Save the display or tightly packed little-endian linear RGBA half floats before metering and bloom |
| `--profile`, `--benchmark N` | Per-pass GPU timestamps for captures, or a separately presented benchmark after eight warm-up frames. Benchmark follows the route unless a shot is set |
| `--tone agx --ev .69 --bloom .084` | Example [display overrides](../../docs/guides/ngin-post-processing.md) |

Use the same scene and exposure for both sides. A full stress run loads the
shop repeatedly. Run editor and player tests sequentially to avoid competing
for GPU and startup resources.

```powershell
python -B Examples/Engine.AfterHours/tools/TestLighting.py --backend d3d12 --stress
python -I Tools/NGIN.Editor/tests/AfterHours.py vulkan
& $shop --shot 620 --door --frames 4 --profile --capture open.ppm --linear open.rgba16f
& $shop --width 2560 --height 1440 --showcase --benchmark 240
```

The [shared lighting package](../../Packages/NGIN.Renderer.Lighting/README.md)
documents light limits, shadow resolution and standalone tests. This room
requests seven shadows and uses an eight-slot atlas by default. Extra shadow
requests retain unshadowed direct lighting. Each budget selects eligible
lights in document order. The first eight active sources feed the diffuse
and glossy probe captures. A circuit change can change that selection.

The moving cart is visible in the raster and window passes. It does not
cast a moving shadow or participate in the static ray mesh. Emissive fixtures
do not cast shadow-map silhouettes. The shutter has a matching analytic
opening for transport. Glass uses one shared reflected view for two panes,
with a wet normal distortion. It does not refract the street or cast caustics.
Crossing or interpenetrating translucent objects need splitting for correct
sorting. The screen-space reflection march and nine box-projected captures
can still show misses or transitions on polished surfaces.

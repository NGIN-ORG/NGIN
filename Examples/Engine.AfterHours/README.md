# After Hours

A radio repair shop after closing. Follow the soldering bench into a dark storeroom,
then look back through a rain-streaked shop window. The [M8.9 journal](../../docs/journal/m89.md)
records the original lighting experiments. [M8.9.1](../../docs/journal/m891.md)
follows the shaded side of the bin through the material cook and the indirect
lighting passes. [M8.9.2](../../docs/journal/m892.md) examines shadow
resolution and visible probe boundaries. The [player](src/Player.hpp) runs in
the standalone executable and the editor's [preview provider](preview/Preview.cpp).
Both submit scene geometry to [NGIN.Renderer.Interior](../../Packages/NGIN.Renderer.Interior).

## Inspect a weld

Stage the workshop as below. The optional weld also needs
[the cooked effects](../../docs/guides/ngin-effects.md#cook-a-program).
The workshop and colour lab do not simulate effects. Staging the project
also stages the bench programs. Before using `ngin stage` directly, run
`./Examples/Engine.EffectsLab/Stage.ps1 -CookOnly`. The editor launcher
handles that step on first use. The welding
bench in Play expects the staged weld program.

```powershell
$shop = 'build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
& $shop --bench --aa quality
& $shop --bench --aa quality --effects build/m10/programs
```

The first command places a suspended torch above the repair vice. The second
starts the arc. Compare the blue light on the vice, smoke above the nozzle
and sparks crossing the lamp. The fixture uses existing scanned industrial
pipe fittings. The weld and its light follow circuit **2**. Press **2** to
switch the circuit, **R** to return to the bench or **T** to fly the route.
To test another cook, point `--effects` at a directory containing `weld.fx`.

The effect runs at 60 ticks per second. It starts at tick 112 unless a
`--shot` is supplied. In bench mode the camera stays independent of this
tick. The previous loop drains while the new loop emits. This fixture
requires independent emitters with lifetimes no longer than the clip and
at most 32,768 output slots per clip. The rig samples opaque depth at the
internal render resolution and blends in linear HDR before downsampling,
exposure and bloom. A steady local light drives scene illumination, letting
the cached indirect solve persist. Sparks emit visible light without
inserting a light or triggering a new probe solve on each birth.

The bench and vice use simplified collision surfaces. The pass has no
per-fragment ordering with glass, secondary reflection or shadow from
the moving particles. Use the separate effects lab to examine smoke crossing
one glass pane.

## Choose the rendering passes

The [M8.10 guide](../../docs/guides/ngin-render-pipeline.md) covers the common
renderer settings and the combined review kit. The numbered launchers below
refer to the earlier standalone M8.9.2 kit.

Irradiance probes remain the default. Try the same frame with the
[geometry-based surface cache](../../Packages/NGIN.Renderer.Lighting/SurfacePatches.md)
by adding `--indirect surface`. It can resolve small patches of colour on
a floor, at the cost of more work when geometry or lighting changes.
`--patch-size` accepts 0.08 to 0.50 metres in surface mode. The workshop
defaults to 0.16 and the lab to 0.08. `--gi cached` and `--gi reference`
control the sample count on either provider. `--indirect off` or `--gi off`
disables both diffuse solves. Add `--no-reflections` to skip ray geometry.
`--local off` removes local lights independently of the GI selection.
The default is `--local clustered`. Pass `--switch-gi` to prepare both
diffuse providers for a live **P** comparison. They share the scene, ray
geometry and reflection resources. Only the selected provider runs.
For surface GI the first solve fills the room immediately. Unchanged lights
and geometry allow a running average over `--surface-batches 8` independent
angular batches. Camera motion alone preserves this work. Interactive views
spread each subsequent batch over `--surface-slices 8` frames. Captures default
to one slice for repeatability unless an [atlas profile](../../docs/guides/ngin-scene.md#optional-render-profile)
specifies the slice count. The Lights panel shows these settings under
**Surface atlas**. Each explicit command-line option overrides the matching
saved field. Use 1, 2, 4, 8, 16 or 32 slices. A fixed
control uses `--surface-batches 1 --surface-limit 4`. The per-channel limit
defaults to 8. Try 12 for a 64-batch still. See the [CPU comparison](../../docs/plans/measurements/m1011-reference.md)
for how clipping affects bright paths. `--bounce-sampling reservoir` tests
one weighted visibility ray per diffuse hit. The default `all` tests every
eligible source. Neither mode reuses visibility across pixels.

The editor enables switching automatically. With a fixed selection the
player skips the other provider's shaders, atlas and patch setup.

The workshop uses short-range GTAO with both GI providers. It attenuates
diffuse bounce within about 22 cm of nearby surfaces. Direct illumination,
emission and specular reflections keep their own visibility. The colour lab
and GI-off views skip this correction. Compare a fixed shot with `--no-gtao`
or see the [window and lighting comparisons](../../docs/journal/after-hours-optics.md).

## Walk through the shop

In the Windows kit, extract everything to a writable folder and run
**2 - Guided tour.cmd**. The first frame loads about 1.5 GiB of cooked data.
The player and editor use inline ray queries when available. They build
a CPU acceleration structure and trace it in a compute shader when the
device lacks ray queries. Expect more startup time and slower light changes
on that path. Static cameras and camera movement reuse the same lighting
until the scene changes.

**13 - Shadow detail** starts at the reported close-up. Press **L** to
move the sphere and **R** to restore the pose. **14 - Control** uses the
same camera and AA with a 512² fixed filter and linear probe interpolation.
This comparison uses the current renderer for both runs.

**12 - Lamp and bin** starts at the reported angle with normal exposure.
**9 - Colour lab** and **10 - Neutral lab** compare paint with identical
geometry and a single white point light. Watch the floor below the ball.
Press **L** to move it and **Space** to toggle the light. The polished and
rough spheres are fixed. These inspection launchers use separate documents
and do not pick up edits to the workshop.

From a staged checkout, run these from the repository root in PowerShell.

```powershell
$shop = 'build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
& $shop --showcase
& $shop --shot 455 --supersample
& $shop --shot 785 --door
& $shop --shot 1100 --backend vulkan
& $shop --showcase --traversal compute --aa quality
& $shop --lab --width 1024 --height 768 --gi reference
& $shop --lab --neutral-ball --shot 600 --width 856 --height 562 --gi reference --aa quality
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
| F3, F4, Escape | Cycle frame diagnostics, cycle anti-aliasing, quit |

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
The packaged editor and workshop share the copy in the review kit.

## Edit the room

The [workshop](content/after-hours.scene.json), [welding bench](content/bench.scene.json)
and [colour lab](content/bleed.scene.json) each own their layout. Select a
named part in the hierarchy or click the actual surface in the lit viewport.
Move, rotate, scale, duplicate, reparent or delete it. Save with Ctrl+S and
use F5 to run the scene. The standalone player accepts the same file with
`--scene`. The three documents are independent, so editing one workshop
doesn't move the furniture in the other.

[Shop.cpp](src/Shop.cpp) reads the project-specific `shop` annotation
preserved by NGIN.Scene. Each mesh specifies a staged cook name, a pivot in
mesh coordinates and optionally a range of parts. Panels carry a normal axis
and texture coordinates for two corners. The standard scene transform owns
position, orientation and scale. The picker, raster geometry, shadow casters
and ray geometry come from those same transformed vertices. The lightweight
editor can inspect the nodes, but needs the provider for the scanned surfaces.

Committing a geometry edit reloads the room and rebuilds its lighting data.
The preview retains the previous geometry during a drag. Lights, the shutter
lift and display settings can change without reloading the scans. Keep the
shutter in the axis-aligned divider opening. Its local Y controls lift. The
cart and lab ball each use a single rigid translation in their own scene.
Light positions, arc origin and weld collision surfaces are separate from
the mesh transforms. Moving a fixture mesh alone leaves its light in place.

## Build on Windows

Run the [full asset cook](tools/README.md) again when upgrading from M8.9. All downloads have source URLs,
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

The CPU placement tests use the tracked sign and lab geometry. Pass the
staged player directory to exercise both full sets of scanned assets too.

```powershell
& $ngin stage --project Examples/Engine.AfterHours/AfterHours.ContentTests.nginproj --configuration Release --output build/m1010/content
& ./build/m1010/content/stage/bin/AfterHours.ContentTests.exe build/players/Engine.AfterHours/stage
```

After staging, `python -B Examples/Engine.AfterHours/tools/Review.py` assembles
a standalone Windows directory and ZIP in `build/m892`. It refuses to overwrite
an existing kit. The kit shares one copy of the scanned materials between
the player and plugin.

## Repeat a comparison

| Option | Meaning |
| --- | --- |
| `--backend d3d12` or `--backend vulkan`, `--validation` | Select the device and optional debug validation |
| `--shot N`, `--tour`, `--showcase` | Pick a tick, run the camera path, run camera plus lighting cues |
| `--bench`, `--effects DIR` | Inspect the vice at a fixed camera or load DIR/weld.fx, independently. Both require the workshop without stress lights. The bench startup conflicts with a tour. |
| `--door`, `--lamp X`, `--off N`, `--emergency`, `--blackout` | Set initial shutter, cart X coordinate, disabled circuit or power state |
| `--shadow-budget 0..512` or `--shadows 0..512`, `--bounce 0..512` | Independent limits on shadowed lights and eligible indirect lights per spatial cell. Both default to 512 |
| `--shadow-policy coverage` or `resolution` | Prefer more shadowed lights (default), or keep the requested face size and give shadows to the highest-priority lights that fit. Unselected lights still illuminate surfaces |
| `--shadow-size 512`, `1024`, `2048` | Requested face size in texels. The default 1024 packs the 24 shop faces into 96 MiB. Denser layouts scale down within that cap. F3 reports the chosen base size |
| `--fixed-shadows` | Replace distance-dependent softening with the fixed 3 × 3 filter |
| `--linear-probes` | Use cheaper trilinear weights instead of smoothing across cell boundaries |
| `--reflection-size 128` or `256` | Directional reflection tile side. The default 128 costs less when lights move |
| `--bounces 1` or `--bounces 2` | Number of diffuse solves when GI is on. Two by default |
| `--traversal auto`, `compute`, `hardware` | Automatic selection, force compute, or require inline ray queries |
| `--lab`, `--neutral-ball`, `--ball X` | Load the colour lab, optionally switch to neutral paint or position the ball between −1.37 and 1.37 metres |
| `--gi off`, `--gi cached`, `--gi reference` | Disable diffuse bounce or use 64 / 512 directions per sample. Reference shares the same spatial approximation |
| `--no-gtao` | Skip the workshop's screen-space contact correction. The diffuse target remains allocated |
| `--no-glass`, `--no-fog`, `--no-reflections` | Isolate transparency, scattering, or the planar, screen and probe reflections. Direct highlights remain |
| `--stress 32`, `--stress 128`, `--stress 512` | Replace room lights with a camera-relative grid of shadow-casting points. Add `--overlap` for maximum overlap or `--brute` for exhaustive shading |
| `--width W --height H` | Output size in pixels |
| `--aa off`, `spatial`, `quality`, `ssaa` | Off, edge-aware filter at native resolution, 150% or 200% in each dimension. `--supersample` selects `ssaa` |
| `--sequence` | With `--capture` and `--frames`, write all frames as concatenated P6 images. Omit `--linear` |
| `--frames N`, `--capture image.ppm`, `--linear image.rgba16f` | Last frame of a fixed-step run. Save the display or tightly packed little-endian linear RGBA half floats before metering and bloom |
| `--profile`, `--benchmark N` | Per-pass GPU timestamps for captures, or a separately presented benchmark after eight warm-up frames. Benchmark follows the route unless a shot is set |
| `--tone agx --ev .69 --bloom .084` | Example [display overrides](../../docs/guides/ngin-post-processing.md) |

Use the same scene and exposure for both sides. A full stress run loads the
shop repeatedly. Run editor and player tests sequentially to avoid competing
for GPU and startup resources.

```powershell
python -B Examples/Engine.AfterHours/tools/TestLighting.py --backend d3d12 --stress
python -B Examples/Engine.AfterHours/tools/TestOptics.py --backend d3d12
python -I Examples/Engine.AfterHours/tools/TestWeld.py --backend d3d12
python -B Examples/Engine.AfterHours/tools/TestAA.py --backend vulkan
python -B Examples/Engine.AfterHours/tools/TestContact.py --backend d3d12
python -I Tools/NGIN.Editor/tests/AfterHours.py vulkan
& $shop --shot 620 --door --frames 4 --profile --capture open.ppm --linear open.rgba16f
& $shop --width 2560 --height 1440 --showcase --benchmark 240
```

The [contact test](tools/TestContact.py) compares a strip around the
sphere shadow to the visible fraction of the light disc. It also checks
for abrupt changes in the gradient under the sphere. The default filter
has a 3.5 texel support limit. Large emitters can still look too sharp.
The lab and workshop use shadow maps on both traversal paths.

The [shared lighting package](../../Packages/NGIN.Renderer.Lighting/README.md)
documents light limits, shadow resolution and standalone tests. This room
requests nine shadows by default, three point lights and six spots.
Lowering the budget favors bright, nearby sources while retaining
unshadowed direct light from excess requests. The
[stress measurements](../../docs/plans/measurements/m1011-shadows.md)
compare 512 and eight slots. The probe solve considers all 15 active sources through
world-space cells. Lowering `--bounce` favours nearby, bright lights per
cell with stable light IDs breaking ties. The console reports the largest
cell and the number of cells clipped. `--gi off` leaves directional
reflections enabled. Add `--no-reflections` to isolate direct lighting.

The player and editor start with the spatial filter. The workshop and tour
shortcuts request 150% resolution. Both supersampled modes reduce linear HDR
before metering. The spatial filter operates on the display path, so compare
it with `--capture`, not the linear buffer. None of these modes reuses frame
history. F4 is a player control. The editor uses the native resolution filter.

The cart and the lab sphere each belong to a translated group in their
respective scenes. Their shadows, reflections and diffuse transport move
with them. Only translation is supported. Emissive fixtures do not cast
shadow-map silhouettes. The shutter has a matching analytic
opening for transport. The room-facing pane samples a mirrored camera
through a wet normal map. Both panes attenuate transmitted light. Glass
does not refract the street or cast caustics.
Crossing or interpenetrating translucent objects need splitting for correct
sorting. The screen-space reflection march and nine box-projected captures
can still show misses or transitions on polished surfaces.

Fog uses 24 angular intervals per intersected light for up to 32 lights.
Larger stress grids use 32 distance steps with clustered lighting. A
quarter-width, quarter-height pass handles most pixels. The composite
integrates the ray again at full resolution where the nearby depth samples
poorly match the visible surface. Thin silhouettes can increase that cost.

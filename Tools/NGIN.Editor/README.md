# Native scene editor

Open a cooked 2D or 3D project, edit its authored transforms, then try the
result in a temporary ECS world. The [editor executable](NGIN.Editor.nginproj)
is optional. Both [standalone players](../../Examples/Engine.Scene/README.md)
can open the same saved document without linking the editor or its UI.

![The Bell Crossing route with live lighting in the native scene editor](docs/viewport.png)

Use **F1** or **Ctrl+Shift+P** to search commands, including actions supplied
by editor extensions. Press Enter to run a selection or Escape to close the
palette. The same registry powers the [headless editor and live command
host](../../docs/guides/ngin-editor-automation.md). The optional [MCP
adapter](docs/mcp.md) lets a local agent inspect and edit a paired session.
The editor starts without an automation endpoint by default.

For [material graphs and collision authoring](../../docs/guides/ngin-editor-assets.md),
select a mesh object and open **Material**, **Graph** or **Mesh** below
its tint channels. The asset inspector has separate undo, save and bake
commands. **Escape** returns to the ordinary object inspector.

## Open the sample projects

Use PowerShell 7 from the repository root with the
[scene player prerequisites](../../Examples/Engine.Scene/README.md#run-from-the-workspace-root)
and a [current CLI](../README.md#build-the-cli). Build from an x64 Visual Studio
developer shell on Windows. The launcher defaults to clang-cl there when
neither CC nor CXX is set. Linux windowed use needs XCB and a display.

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1
```

[Open-Editor.ps1](Open-Editor.ps1) prepares the two player stages and
CLI snapshots and runs the editor with Vulkan. Pick **Engine.2D** or
**Engine.3D** under **Projects** to change scenes. To reopen a prepared
checkout without the developer shell or a build, use one of these commands.

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -NoBuild
.\Tools\NGIN.Editor\Open-Editor.ps1 -NoBuild -Scene 2D
.\Tools\NGIN.Editor\Open-Editor.ps1 -NoBuild -Api d3d12
```

## Launch a demo

Choose a `-Scene` value on [Open-Editor.ps1](Open-Editor.ps1). Leave off
`-NoBuild` the first time and after a provider ABI change. For example,
`./Tools/NGIN.Editor/Open-Editor.ps1 -Scene AfterHours -Api d3d12`
opens the workshop. Press **F5** for project Play in a lit preview,
**F7** to pause or resume and **F6** for one tick. **F5** or **Esc**
returns to Edit. Use `-Lightweight` for the generic cooked preview and
editor movement without the project's native module.

| Scene | What opens |
|---|---|
| `3D`, `2D` | The built-in project examples with generic editor movement |
| `Briar`, `Kingfisher`, `Review` | [Bell Crossing](../../Examples/Engine.Forest/README.md) with the trail game and voxel play |
| `Meadow`, `Basin`, `Mere`, `Rowan` | Alder Reach, streamed terrain and the Rowan Mere effects variant |
| `Blank -World Northwater` | A named terrain document, created on first use |
| `Sponza`, `Chapel` | Architectural lighting scenes from [Meadow](../../Examples/Engine.Meadow/README.md) |
| `AfterHours`, `Bench`, `Bleed` | The workshop, welding bench and colour lab. [Prepare the assets first](../../Examples/Engine.AfterHours/tools/README.md). |
| `Weld`, `Spillway`, `Seeds`, `Dust`, `Burst`, `Shower` | [Effects Lab](../../Examples/Engine.EffectsLab/README.md) clips |
| `Quay` | [Pier 07](../../Examples/Engine.Quay/README.md) |
| `Mixed` | [Mosslight Island](../../Examples/Engine.Mixed/README.md), split renderer comparison during Play |
| `Woodland` | [Mosslight](../../Examples/Engine.Woodland/README.md), the 2D platformer |
| `Harbor` | [Porto Lume](../../Examples/Graphics.Harbor/README.md), the animated harbour tour |

For [Alder Reach](../../Examples/Engine.Meadow/README.md), run
`./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Meadow -Api d3d12`.
Use **F5** to play, **WASD** to walk, the arrows to look, **E** for the
gate and **Space** or **J** to jump. The [material and mesh
guide](../../docs/guides/ngin-editor-assets.md) uses the gate for its
examples. Rebuild once without `-NoBuild` for each scene using a native
preview module after changing the private provider interface.

To edit the [Bell Crossing route](../../Examples/Engine.Forest/README.md),
run `Open-Editor.ps1 -Scene Briar` once from the developer shell. This also
builds the forest's preview pack in `build/editor/briar` and stages the
lit renderer in `build/editor/provider`. Launch it again with
`-NoBuild -Scene Briar`. Pass `-Lightweight` to skip the plugin. Once cooked,
the forest is listed with the other projects. The launcher loads the
renderer when started with `-Scene Briar`, `-Scene Kingfisher` or `-Scene Review`.
Saving writes `Examples/Engine.Forest/content/briar.scene.json`. The shipped
game generates its detailed vegetation and lighting around the authored
landmarks. The editor can switch between a lightweight cooked view and a
[live scene preview](docs/scene-preview.md) when a provider is available.
Use **Lit** in the Scene toolbar or press F8.

## Build or package the selected game

Open **Projects** with **Ctrl+4** and choose **Project tools**. In a
trusted workspace the [launcher](Open-Editor.ps1) enables validation,
cooking, building, launching and packaging through the native CLI.
Save before launching or packaging. Use **Output** to review a task,
or **Stop** to cancel it and its child processes. Logs are saved under
`build/editor/logs`. See the [command mapping and troubleshooting guide](../../docs/guides/ngin-editor-workspace.md#run-project-tools).

For an end-to-end check in a disposable checkout, first launch the staged
editor once to create the workspace and player snapshots. From the repository
root, run the following in a developer shell. Use the actual path to the
editor test executable in your build. This clicks Validate, Cook, Build and
Package for Engine.3D and writes the configured demo ZIP in `dist`.

```powershell
& ./build/editor-win/EditorJobTests.exe --publish-smoke (Resolve-Path ./build/dev/Tools/NGIN.CLI/ngin.exe).Path $PWD.Path (Resolve-Path build/editor/workspace.json).Path (Resolve-Path build/editor/Engine.3D.json).Path
```

## Recover unsaved work

Interactive windows checkpoint each committed edit to a hidden sibling
named `.<scene filename>.ngin-recovery`. Save, undo to the saved revision
or explicitly discard changes to retire the checkpoint. A drag in progress
and transient play state are excluded. Bounded tests and captures leave
recovery files alone.

On restart, **Open copy** validates the draft and opens a numbered sibling
such as `grove.recovered-1.scene.json`. Existing files are never replaced.
Ctrl+S now saves the copy. The original remains in Projects. A recovered
copy uses the cooked view and has no project build or launch actions.
If the original changed on disk the prompt warns about that conflict.
**Later** leaves the draft in place and pauses automatic checkpoints for
this scene. Save new edits manually. Reload the scene to review the draft
again. **Discard** in the recovery prompt removes only the offered draft.
If a draft is damaged or incompatible with the current pack, the editor
keeps it untouched and reports the error. See the [recovery contract](../../docs/guides/ngin-editor-commands.md#recover-committed-edits).

## Browse scene assets

Open **Assets** and use Ctrl+F to find a mesh by name or ID. Click its
usage count to select and frame the next object using it. A taller dock
or floating panel expands the thumbnails and shows texture resolution.
In projects with source inputs, **Import** previews the current source
files in memory. **Restore** switches back to the cooked pack. A failed
preview keeps the previous assets and edits.

## Paint tiles

In a 2D project, choose a mesh in **Assets** and press **B** or choose
**Tiles**. If an object is selected its mesh can also supply the initial
brush. Drag to paint across the XY unit grid, using bottom-center anchors.
Hold Shift while starting a stroke to erase painted cells. Escape cancels
a stroke. Each release is one undo step. Hand-placed objects stay intact.
Press B again or choose a transform tool to return to object editing.

In either pipeline, drag a mesh onto a hierarchy row or the inspector mesh
field to replace a binding. Dropping it in the scene places a new instance.

## Paint and preview the route

![Terrain workspace with the lit Bell Crossing scene and a camera track](docs/landscape-46.png)

Open **Window → Landscape** (Ctrl+7) in a 3D scene. Ctrl+8 gives the scene
and map their own layout. White marks show mesh origins, the amber path
connects camera keys and blue lines mark the eye and field of view. North is
−Z and east is +X. The map shows the edited height field with shaded
relief, contour lines and density samples. A connected terrain provider
adds its ground elevation. The player generates the final foliage.

- Scroll over the map to zoom around the pointer from 8 m to 1024 m.
  Middle drag pans. **Eye** centers on the current camera. **Origin** returns
  to the 64 m map at the world origin. Ctrl-click jumps the camera focus
  to the terrain under the pointer.
- Choose Raise, Lower, Grow or Clear, adjust the radius and drag on the map.
  Height controls the displacement per stamp for Raise and Lower. The wind
  multiplier applies to the whole landscape. Clear excludes procedural
  vegetation in the painted area.
- **Biome** paints meadow, spruce, birch or autumn regions. Use the second
  pair of ± controls to choose a region. The shaded map shows the blend.
- Choose **Plant**, a species and its scale. Click once or drag to position
  a single tree. **Move** and **Erase** use the picked tree in the lit
  viewport or the nearest planted tree within the radius on the map.
  Clear affects only procedural growth. Plant within [−512, 512) m on both
  axes, with up to eight trees per 16 m cell.
- Press **B** or choose **Scene brush** to paint in the viewport. The ring
  follows the ground. Without a terrain provider the base is the XZ plane.
  Picking samples the original surface throughout a stroke. Escape cancels.
  Release to record one undo step. B returns to object editing.

Click or drag the camera strip to choose a time. Orbit, pan and zoom the
scene, adjust the vertical field of view with Lens, then choose Set key.
Keys snap to the playhead within five pixels.
Replace or Delete edits the current key. Preview runs the track at 60 ticks
per second. The strip extends beyond the last key for longer recordings.
Save, then launch the forest player from the repository root with
`--scene Examples/Engine.Forest/content/briar.scene.json --camera-route`.

## Arrange the workspace

Drag a tab to the middle of another panel to group them, to an edge to split
or to the tab strip to reorder. A highlight previews the drop. Drag the gap
between panels to resize. Drag outside the window, hold Ctrl on release, or
use the outward arrow to create an independent native window. Drag a tab
back or use the return arrow. Closing a floating OS window brings its panels
home. The × hides a tab. Use **Window** to show it again.

The square button or Ctrl+Space maximizes the group under the pointer.
Repeat to restore. Ctrl+1 through Ctrl+7 show Scene, Hierarchy, Inspector,
Projects, Assets, Details and Landscape. Ctrl+0 resets the panel layout. On normal
exit, interactive sessions save `.ngin-editor-layout` beside the workspace
snapshot or in the working directory for a direct scene. Bounded and
offscreen tests ignore saved settings. [Design notes](../../docs/guides/ngin-editor-design.md)
explain the decisions and research.

D3D12 is available on Windows. Omit `-NoBuild` after changing code, assets,
project manifests or the checkout location. **Save writes the source
scene under `Examples/Engine.Scene/content/`.** To keep the samples
unchanged, [work on a disposable copy](../../docs/guides/ngin-editor-workspace.md#compare-a-saved-scene-with-a-player).
The same guide explains how to pass other CLI snapshots or use
`--scene <path> --pack <path>` directly. Append `--2d` for a 2D file.

### Change layouts

Choose **Window → Save my layout** to bookmark the current groups, splits
and floating windows. **My layout** restores that arrangement and keeps the
main window where you placed it. The bookmark persists across restarts in
`.ngin-editor-layout.saved` alongside the last session's layout.

Use **Ctrl+8** for a large perspective viewport beside the terrain tools.
Use **Ctrl+9** for assets, hierarchy and GPU inspection. **Ctrl+0** returns
to the default layout. These commands leave edits and camera position
untouched. Bounded and offscreen runs never write desktop settings.
Pass `--terrain-layout` to a 3D editor window or `--capture` invocation
to start with the terrain layout and ignore saved preferences.

## Try a round trip

1. Select **Grove** in the hierarchy. Drag its red arrow and release. All
   three pines move together. Undo once, then redo.
2. Select **West pine** in the viewport. Enter a position, rotation or
   scale in the inspector. Save and click the reload arrow in **Hierarchy**.
   A reload starts new history at the saved pose.
3. Edit another value and undo it. Make an unsaved change and press **F5**.
   Move with the arrows, pause with **F7**, then hold an arrow and
   tap **F6** to advance one tick. Select another object to inspect and
   move its live pose. With play paused, **Keep pose** in the inspector
   stops and copies just that object's local transform into one undo step.
   This also works for a parent without a mesh.
4. Stop with **F5** or **Esc**. The unsaved pose, history, selection,
   grid and camera return. Switch projects to try the orthographic view.
   Closing, switching or reloading a dirty document offers Save, Discard
   and Cancel.

| Input | Effect |
| --- | --- |
| Click a hierarchy row or mesh | Select by stable object ID. Ctrl-click adds or removes a member. Empty space clears selection. |
| Ctrl+N, F2, Ctrl+D, Delete | Create, rename, duplicate or remove an object and its descendants. |
| Ctrl+Shift+D | Make a linked prefab copy of the current selection and its descendants. |
| Drag a hierarchy row | Drop on a parent or on empty hierarchy space to keep world pose while changing parent. |
| W, E, R | Move, rotate or scale the selection about the active pivot in world axes. |
| X | Toggle 0.25 m, 15 degree and 10 percent snapping for the gizmo. |
| Drag an Assets row into Scene | Place a mesh. In a terrain preview the pivot rests on the ground at the snapped XZ position. A ray that misses the ground leaves the scene unchanged. Select an asset and click the inspector mesh field to replace the current one. |
| Click a field, type, Enter or Tab | Apply a local value. Tab advances to the next field. |
| Drag a field horizontally | Preview values and commit one command on release. Escape cancels. |
| Tint and opacity | Click the swatch to choose a hue, drag in the square for saturation and value, or change opacity on the checkerboard strip. Esc cancels a drag. Tab cycles numeric linear RGBA fields between 0 and 1. The 2D renderer blends alpha and the 3D renderer uses ordered coverage. |
| Matrix / reset arrow | Edit the affine entries directly or restore the identity transform. |
| Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z | Undo or redo a command. |
| Ctrl+S | Save the current document. |
| Ctrl+F | Find an object by name or ID, including children in collapsed branches. Hover over Assets first to filter meshes. Enter selects the first match. Esc clears the active search. |
| Ctrl+R | Reload an externally recooked asset pack. Works during play and preserves edits and history. |
| Ctrl+Shift+R | Preview edits to the current project's asset sources in memory. Ctrl+R restores the disk pack. |
| Hold right mouse in perspective | Look around, use WASD to fly and E/Q to rise or descend. Scroll to adjust speed from 0.5 to 128 m/s. Release or press Esc to stop. |
| Shift + right drag, middle drag, wheel | Orbit in perspective, pan in either view, zoom around the cursor. Right drag also pans in 2D. |
| Right-click or Shift+F10 over a row or viewport | Show actions for that object, mesh or scene location. Use the arrow keys and Enter to choose one. Esc dismisses the menu. Right-clicking a member preserves the group selection. |
| Double-click a hierarchy row, mesh or tab | Frame the object, open the Mesh inspector or maximize/restore the panel group. |
| Hover a control | After 450 ms, show the command, any shortcut and why a disabled control is unavailable. Works in detached panels too. |
| F4 | Save a [diagnostic report](../../Examples/Engine.Meadow/README.md#frame-times-and-issue-reports) locally. |
| F8 | Switch between the cooked mesh and lit rendering when a scene preview provider is available. |
| F, G | Frame the selected mesh or scene, toggle the work grid. |
| F5, F7, F6 | Start or stop play, pause or resume, pause and advance one tick. Generic editor movement also accepts Space to pause. |
| Arrows, W and S in generic play | Move the selected object along X, Y and Z. With no selection the first mesh moves. |

Rotation uses degrees and the local rotation matrix `Rz × Ry × Rx`. Sheared
or singular transforms fall back to matrix fields. A singular parent prevents
world-axis drags. Picking tests the indexed triangles in painter order for
2D and by depth for 3D. Transparent texture pixels still count as geometry.

## Reuse a prefab

Select an object in the hierarchy and choose **Edit → Linked copy**. Move
the new instance away from its source with W. Change its tint, then click
**Linked to** in the inspector to select the original. Rename the original,
select the copy and click **Refresh**. The name updates and the copy keeps
its own tint. **Revert** resets overrides but leaves the root where you put
it. **Unlink** makes the copy independent. These operations support undo.

To link across projects, save the source scene, select the original and
choose **Edit → Copy source** (Ctrl+Shift+C). Switch projects and choose
**Edit → Paste link** (Ctrl+Shift+V). The destination pack must contain the
same mesh IDs. Click the project name in the inspector to open the original.
Refresh and Revert read the last saved source. Missing projects leave the
instance untouched.

An unlinked parent can contain linked child instances. Copying that parent
as a prefab preserves their links. Select the child to refresh its own
source. Select the parent to refresh the entire group from its template.
Links survive a save and reopen. The engine can read the scene without
editor software. Keep the source hierarchy intact while linked.
See [inheritance and recovery](../../docs/guides/ngin-editor-commands.md#linked-scene-prefabs).

## Inspect a frame

Open Details (Ctrl+6) while the Scene view is visible. Scroll to inspect
pass timings, source paths and the selected object's material and geometry.
In the lit forest, use Normals, Materials, Distance or LOD to inspect the
provider. The counters and GPU timing are requested only while Details is
visible. Use **Edit mesh** for the cooked pipeline.

Choose **Capture frame** in a cooked 2D or 3D view to hold one viewport
graph while the scene continues rendering. The capture waits for its own
GPU submissions when timing is available. Step through passes with the
arrows to inspect dependencies, external waits, barriers and resource
access. T and B identify transient texture and buffer slots. Bars span
their first through last use, with the selected pass in amber. Memory
counts graph-local payload and excludes imported resources and driver
overhead. **Return to live** resumes rolling measurements.

Select a 3D mesh and click LOD to isolate all instances. The panel reports
delayed GPU decisions for the selected instance and total draws for the
isolated set. Green indicates full detail, amber and violet indicate
coarser levels. Overdraw blends 12.5% amber for each surviving fragment
with depth disabled. Freeze locks the culling frustum while the viewport
camera moves. LOD continues to respond to the current camera.

Bounds draws projected rectangles for the visible geometry of each subtree.
Motion draws a marker per instance and an arrow at ten times the last tick's
translation. Use play mode to see motion. Choose Scene to return to editing.
The meshlet diagnostics use the selected cooked geometry. The forest player's
procedural cell stream has its own [profiling switches](../../Examples/Engine.Forest/README.md).

## Ownership

- [NGIN.Editor](../../docs/guides/ngin-editor-commands.md) owns selection,
  edit history, hierarchy poses and guarded saves. It uses Scene and Base IO.
  It can run without an ECS world, window, GPU or UI.
- The [controller](src/Controller.cpp) owns the editable snapshot and
  constructs [NGIN.World](../../docs/guides/ngin-world.md) from current
  edits only during play. The preview runs the sample fixed-step movement
  system or the selected project's [play callback](docs/scene-preview.md).
  Stopping destroys the host's play world.
- The [display](src/Display.cpp) hosts the selected
  [renderer](../../docs/guides/ngin-renderer.md) and NGIN.UI on the same
  GPU target. Each window frame presents once. Only explicit verification
  and capture read pixels back. The inspector currently understands
  reflected transform fields and material multipliers. Open Details for
  draw counts, per-frame upload bytes, delayed GPU timings and asset
  revisions. Timing is enabled only while the panel is active.

To preview changes to a mesh or texture, edit a project source such as
`Examples/Engine.Scene/content/palette.asset.json` in a text editor, then
choose **Edit → Preview sources**. The editor uses the host
[asset cooker](../../docs/guides/ngin-assets.md#cook-in-memory) on the files
selected by the same generator declaration as the active pack. The Assets
list shows the imported filenames and Details identifies the mesh and texture
sources. A bad input leaves the last good preview active.

**Preview sources only updates the open editor session.** Ctrl+S writes the
scene on the Object page and saves recipes on an asset page. Rebuild the
product for new sources or use Bake to export overrides. Regenerate
the product snapshot after adding or removing inputs. Standalone scene/pack
pairs, including the extra Briar project, have no asset input list.

The editor holds a byte snapshot of the cooked pack so another process can
replace it on Windows. Rebuild the product with the same output directory,
then choose **Edit → Reload assets**. A failed parse or missing reference
keeps the previous data, including assets referenced only by undo or redo.
The [preview cache](src/Previews.cpp) renders small indexed geometry
thumbnails on demand and retires unused textures after three frames.

## Verify the editor

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -NoBuild -Verify
.\Tools\NGIN.Editor\Open-Editor.ps1 -NoBuild -Verify -Api d3d12 -Validation
.\Tools\NGIN.Editor\Open-Editor.ps1 -NoBuild -Frames 12
```

Verification exercises inspector scrubbing, cancellation, 30 simulation
ticks, Stop and project switching. The original image must return exactly.
The p95 sample times 60 edits after five warmups at 1408 × 832, from
controller update through offscreen GPU completion. It excludes OS input,
target creation, readback and presentation. Use a release build without
validation for timings.

The standalone test harness cooks a local pack and exercises both views.
It also tests document interactions using synthetic platform input. The
controller test saves its copy under the build directory.

`Editor.Recovery` terminates a writer without running destructors, then
opens the same isolated fixture in a second process. `Editor.PlayStress`
checks 100 play/stop cycles on both 2D and 3D documents with 513 instances
and an unsaved edit. After eight warm-ups, post-stop Windows private bytes
must remain within 8 MiB of baseline.

With desktop tests enabled, `Editor.vulkan.PlayStress` and
`Editor.d3d12.PlayStress` exercise the full native window on Grove. Run
the editor with `--verify-play` and the usual scene, pack and API options
to repeat this check. Each cycle advances four fixed ticks, presents the
play world, stops and presents the restored edit world. After eight warm-up
cycles the test samples 100 stops, draining outstanding submissions before
each measurement. Windows private bytes and GPU usage, when reported, must
remain within 32 MiB of their separate post-warm-up baselines. The test
reports baseline, peak and final bytes. It does not record desktop settings
or save a scene.

```sh
cmake -S Tools/NGIN.Editor -B build/editor-tests -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_EDITOR_WINDOW=ON
cmake --build build/editor-tests
ctest --test-dir build/editor-tests --output-on-failure --no-tests=error
```

On Windows add `-DCMAKE_C_COMPILER=clang-cl -DCMAKE_CXX_COMPILER=clang-cl`
at configure time. Omit `-DNGIN_EDITOR_WINDOW=ON` without a desktop. Set
`-DNGIN_EDITOR_SOFTWARE=ON` to allow a software adapter and
`-DNGIN_EDITOR_VALIDATION=ON` to request API validation. Run the
[session tests](../../docs/guides/ngin-editor-commands.md#run-the-focused-tests)
separately for persistence, conflict handling and history.

### Windows property edit latency

Run the focused tests from the repository root or use the second command
to measure D3D12 without validation.

```powershell
ctest --test-dir build/editor-tests -V -R 'Editor\..*EditLatency'
.\build\editor-tests\NGIN.Editor.exe --d3d12 --scene Examples/Engine.Scene/content/grove.scene.json --pack build/editor-tests/content.ngap --verify-edit
```

`--verify-edit` drives the X position field in the native inspector on the
cooked Grove scene. Before timing, it compares offscreen images at −0.25
and +0.25 with selection guides hidden. At least 64 viewport pixels must
change. After the first native presentation and eight warm-up edits, the
test commits 100 alternating positions. Every sampled frame must submit
the expected world transform for the same object and resident assets.
Undo must restore the original scene. The test saves neither the document
nor the window layout.

The timer starts when the session accepts a changed transform and ends
when the swapchain's `Present` call succeeds for that frame. This includes
the final snapshot refresh, UI work, rendering submission and any surface
retries. No pixel readback runs inside the interval. This software timing
excludes input delivery and does not measure compositor delay, scanout or
when pixels become visible on the monitor. The nearest-rank p95 must stay
below 100 ms.

On Windows Release with an RTX 4080 at 1408 × 832, 128,788 viewport
pixels changed between poses on both APIs. Each run presented 109 frames.
All timings below are in milliseconds.

| Backend | p50 | p95 | p99 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| D3D12 | 5.864 | 5.949 | 5.983 | 7.967 |
| Vulkan | 5.835 | 6.538 | 6.782 | 7.099 |
| D3D12 with API validation | 5.851 | 5.941 | 5.969 | 6.004 |
| Vulkan with API validation | 6.497 | 8.267 | 8.668 | 8.976 |

### Windows play verification

With the test build above, run the focused set from the repository root.

```powershell
ctest --test-dir build/editor-tests -V -R 'Editor\.(Recovery|.*PlayStress)$'
.\build\editor-tests\NGIN.Editor.exe --d3d12 --scene Examples/Engine.Scene/content/grove.scene.json --pack build/editor-tests/content.ngap --verify-play
```

In the M5 Windows Release run on an RTX 4080 the native Grove window
presented 216 frames per test. Values are bytes sampled after Stop.

| Backend | Private baseline | Private peak | Private final | GPU throughout |
| --- | ---: | ---: | ---: | ---: |
| D3D12 | 216,793,088 | 217,468,928 | 217,464,832 | 46,284,800 |
| D3D12 with API validation | 227,037,184 | 228,585,472 | 228,585,472 | 47,341,568 |
| Vulkan with API validation | 241,807,360 | 242,860,032 | 242,728,960 | 79,536,128 |

An additional D3D12 run with `NGIN_D3D12_GPU_VALIDATION=1` and
`--validation` exceeded the 32 MiB gate. Private bytes grew from
288,026,624 to 382,226,432 while GPU usage held at 52,338,688. A static
1,300-frame window also showed sustained private memory growth with that
instrumentation. The cause remains open. The ordinary validation run does
not enable this extra GPU instrumentation.

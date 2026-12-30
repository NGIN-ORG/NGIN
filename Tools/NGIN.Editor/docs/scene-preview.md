# Live scene preview

The editor can draw a project-specific view in its Scene tab. This lets a
game render procedural detail from the current edit or play snapshot while
the editor still handles camera controls, selection, terrain strokes, undo
and saving. No preview module is needed to edit a cooked project.

## Try a provider

After [preparing the After Hours assets](../../../Examples/Engine.AfterHours/tools/README.md),
run `./Tools/NGIN.Editor/Open-Editor.ps1 -Scene AfterHours -Api d3d12`.
Choose **Window > Lights** to compare direct light and surface GI, open
the shutter, switch circuits or drag a light parameter. Use **Post FX** to
grade the image. Save the document with Ctrl+S. The custom provider loads
the shop from staged materials and meshes. The regular scene pack holds a
linear 16 × 16 swatch of Rob Tuytel's Metal Plate scan, averaged from the
2048 × 2048 base color. Select an object in the lit view to edit its transform. **F8** or
`-Lightweight` shows the cooked fallback and grid. Press **F5** for the
player, **O** for the shutter, **Tab** to select a lamp, **Space** to
toggle it and **1** through **5** to switch circuits. **B** and **M** toggle blackout
and emergency power. Stop to discard these play-only changes. Use
`-Scene Bench` for the welding bench or `-Scene Bleed` for the color lab.

Run `./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Meadow -Api d3d12` to
open [Alder Reach](../../../Examples/Engine.Meadow/README.md). Its
[provider](../../../Examples/Engine.Meadow/preview/Preview.cpp) shares
the project's renderer and game with its standalone player. Use **F5**
for play, **WASD** to walk, arrows to look, **E** to lift the gate and
**Space** or **J** to jump. **F7** pauses the simulation, **F6** advances
one tick and **F5** or **Esc** stops play. Scenes using generic editor
movement retain **Space** as an additional pause shortcut.
The same project also provides `-Scene Basin`, `-Scene Mere`, `-Scene Rowan`,
`-Scene Sponza` and `-Scene Chapel`. The last two need the staged architectural
assets. Sponza exposes 25 material groups. Moving Red curtains moves all
curtains in that group. Chapel exposes 14 movable furnishings and doors.
Its structural shell stays fixed. Changes to group transforms take effect
in the lit geometry on commit. Rowan adds the cooked effects to Mere.
Press **Space** for an impact.

Run `./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Briar` in a developer
shell to build the player-independent `Briar.Preview` plugin, stage it
through NGIN and launch the editor. Add `-NoBuild` on later launches.
Use `-Lightweight` to skip loading the plugin entirely. For a bounded
GPU test use `-Scene Briar -Verify -Validation`. It repeatedly moves the
selected gate, cancels the edit and tests the camera and shading switch.

The plugin uses the same procedural terrain, streams, sun shadows,
materials and display transform as the player. It draws directly into
the editor target. Moving or tinting landmarks updates the changed mesh
and cluster bounds. Terrain strokes and edits that change mesh size rebuild
the preview. Its indirect light cache includes the static woodland only.
Press **F5** to play with the same game, HUD and ambience as the standalone
player. **Tab** toggles the guide, **V** switches to voxel play, **M** toggles
sound and **F** toggles flight. Voxel edits are temporary. Stopping play
restores the editable woodland and releases the audio session.

Pass `--preview-library` with the absolute path of a trusted native library
built with the same C++ ABI, package versions and configuration as the
editor. This loads executable code in the editor process. Scene files and
workspace snapshots cannot supply that path.

For a direct document, the provider belongs to the `--scene` file. In
workspace mode it belongs only to the explicitly supplied `--extra-3d`
or `--extra-2d` scene. Add `--open-extra` to select that source immediately. For example,
with the editor, document, cooked pack and module paths in PowerShell
variables, run these commands separately.

```powershell
& $editor --scene $scene --pack $pack --preview-library $module --terrain-layout
& $editor --scene $scene --pack $pack --preview-library $module --capture view.ppm
& $editor --scene $scene --pack $pack --preview-library $module --verify
```

The lit view starts at the first authored camera key when one exists.
**F8** switches to the cooked editing mesh at the same camera. Open Details
to inspect normals, materials, distance or levels of detail on a lit scene.
The host displays provider counters alongside the most recent picked position.
Switch to the editing mesh for the isolated patch and overdraw tools.
The terrain brush follows the provider's ground surface. Its live
outline and map preview accompany the drag, then the provider receives
the committed terrain on release. The timeline samples the camera at
60 ticks per second. During play the simulation clock drives animation.

Moving the Scene tab to another window keeps the provider attached.
Switching to a different project releases its context. A recoverable draw
error in interactive use returns to the cooked mesh and displays the cause.
Offscreen and bounded checks fail on a rejected preview.

## Implement a provider

See the [shared header](../../../Packages/NGIN.Editor/include/NGIN/Editor/Preview.hpp)
and [test module](../tests/PreviewFixture.cpp). Export
`NGIN_GetPreviewProvider` with C linkage. Return a versioned table with
module-owned storage. The host checks the version and callbacks before
creating the context. Rebuild all providers with the editor for preview ABI 16.
Set `indirectMask` from the methods supported by the view. For configurable
Surface lighting, publish the model and its defaults in `defaults.surface`.
Read `PreviewFrame::rendering.surface` in both Edit and Play. Leaving the
model at `Default` keeps the quality controls hidden.
A project with a single stationary terrain reference may supply its mesh ID
in `originMesh`. The session requires that root to remain at the origin.
The inspector labels the transform as fixed. Transform commands, deletion,
duplication and reparenting check the same rule before committing an edit.
The host sends `PreviewFrame::weather` by value on each draw. A provider
that implements those controls sets `PreviewProvider::supportsWeather`.
The [weather commands](../../../docs/guides/ngin-editor-automation.md)
are available only during a live draw from a supporting provider.
Meadow opts in. Briar and the generic cooked preview use their own lighting.

For live [post processing](../../../docs/guides/ngin-editor-commands.md#scene-post-processing),
set `PreviewProvider::supportsPostProcessing`. Each draw receives a copy of
`PreviewFrame::postProcessing` including a slider preview during a drag.
Keep adaptation history in the view. Honor `freezeExposure` and `postDebug`
for [exposure inspection](../../../docs/guides/ngin-editor-automation.md#inspect-exposure).
Debug modes 0 through 3 select the normal image, histogram, false color
and calibration respectively. Providers without this capability leave
the flag false. The editor can still save the authored settings.

For [live local lights](../../../docs/guides/ngin-editor-commands.md#lights-and-circuits)
set `PreviewProvider::supportsLights`. The host passes `PreviewFrame::lights`
including transient drags and `PreviewFrame::objects` including transform-only
nodes. Both spans expire when the draw returns. A non-streamed provider
that supports a direct-only comparison sets `supportsSurfaceGI` and
honors `PreviewLighting::Surface` and `PreviewLighting::Direct`. See the
[After Hours provider](../../../Examples/Engine.AfterHours/preview/Preview.cpp).

For selectable GI and antialiasing set `supportsRendering` and provide
`defaults`. Declare available indirect methods with the `indirectMask`
bitset using `PreviewBit`. A provider with surface GI support starts
with surface cache and probes enabled. For example, the Chapel provider
also sets the hybrid bit. When the document cannot use a requested
method the host reports it. Each draw receives `PreviewFrame::rendering`.
Use `view.rendering` for inspection. Preview changes stay local until
`scene.applyRendering` writes the indirect method, AA, shadow policy,
face size and light budget as one undoable edit. See the
[profile controls](../../../docs/guides/ngin-render-pipeline.md#editor-and-persistence).
`scene.resetRendering` restores the provider defaults.

The host supplies a borrowed device, a color target and a rectangle in
physical pixels with a top-left origin. Submit work on the graphics queue.
The target starts and must finish in `ColorAttachment` access. The editor
draws its tools over the result and owns presentation. The world snapshot,
landscape and frame are valid for the duration of a draw. Keep exceptions
within the module and report failures through the return value. Reject an
unsupported scene before changing the target. Drain outstanding work in
`destroy`. The host releases the provider context before its graphics
device and keeps the library loaded until device teardown completes.

The frame includes the effective asset pack and the absolute path of the
module selected by the host. A provider can load its staged resources
relative to this location. The host also supplies an inspection view and
optional diagnostics output. Skip instrumentation if the output is null. Otherwise fill
the counters for this draw and leave `gpuUs` negative when
timestamps are unavailable. An optional `pick` callback receives a world-space
ray with unit direction. Return true for a definitive answer, using object
ID zero on a miss. Return false to defer to the cooked mesh. Keep IDs and
positions needed to answer picks in provider-owned storage. Picking can
occur between draws, when the borrowed frame is no longer valid.

Streamed scenes and local scenes use the same Play contract.
The optional [play callback](../../../Packages/NGIN.Editor/include/NGIN/Editor/PreviewQuery.hpp)
starts with `begin` and tick zero. Copy the necessary simulation state
and live collision shapes during this call. Each subsequent update gives
the current input and target tick. Advance only the difference at 60 Hz.
An update may arrive with zero elapsed ticks. Use `elapsed` for the
simulation delta in seconds and `paused` for presentation such as audio.
The host provides no game input while paused except on a single step.
Preserve object IDs, order
and count, write previous and current world poses into the temporary
snapshot and return an eye, unit forward vector, optional vertical field
of view in radians and optional status text. Each draw receives `playing`,
the borrowed `document` and an `editing` flag for transient drags. A provider
can defer expensive uploads until commit. Use `stop` to release play-only
resources even on failed startup or loss of the rendering context.
The host restores the edit camera on stop. **Keep Pose** converts the
selected snapshot pose back to local space as one undoable edit.
All inputs and returned shape pointers are borrowed for one call. Do
not retain the host's document, callbacks, buffers or input. Providers
without this callback use the generic editor movement simulation.

The [Windows integration test](../../../Examples/Engine.Meadow/tests/Parity.py)
drives a live provider through the command host. It checks the replay,
pose transfer, collision edit and undo, and atomic weather overrides without
writing the source scene.

`--verify` exercises project Play, captures a moving frame, steps once
while paused and checks that stopping restores the complete authored
document and edit camera. It checks that changing the camera and pressing F8 each update
the rendered viewport. It then runs the existing edit, play, reload and
GPU checks with the deterministic cooked pipeline. Native docking tests
also exercise a module that writes the camera orientation into RGB.

# Live scene preview

The editor can draw a project-specific view in its Scene tab. This lets a
game render procedural detail from the current edit or play snapshot while
the editor still handles camera controls, selection, terrain strokes, undo
and saving. No preview module is needed to edit a cooked project.

## Try a provider

Pass `--preview-library` with the absolute path of a trusted native library
built with the same C++ ABI, package versions and configuration as the
editor. This loads executable code in the editor process. Scene files and
workspace snapshots cannot supply that path.

For a direct 3D document, the provider belongs to the `--scene` file. In
workspace mode it belongs only to the explicitly supplied `--extra-3d`
scene. Add `--open-extra` to select that source immediately. For example,
with the editor, document, cooked pack and module paths in PowerShell
variables, run these commands separately.

```powershell
& $editor --scene $scene --pack $pack --preview-library $module --terrain-layout
& $editor --scene $scene --pack $pack --preview-library $module --capture view.ppm
& $editor --scene $scene --pack $pack --preview-library $module --verify
```

The lit view starts at the first authored camera key when one exists.
**F8** switches to the cooked editing mesh at the same camera. The GPU
inspection overlays use that mesh. Object picking also uses the editing
mesh. The terrain brush follows the provider's ground surface. Its live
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
creating the context.

The host supplies a borrowed device, a color target and a rectangle in
physical pixels with a top-left origin. Submit work on the graphics queue.
The target starts and must finish in `ColorAttachment` access. The editor
draws its tools over the result and owns presentation. The world snapshot,
landscape and frame are valid for the duration of a draw. Keep exceptions
within the module and report failures through the return value. Reject an
unsupported scene before changing the target. Drain outstanding work in
`destroy`. The host releases the provider context before its graphics
device and keeps the library loaded until device teardown completes.

`--verify` checks that changing the camera and pressing F8 each update
the rendered viewport. It then runs the existing edit, play, reload and
GPU checks with the deterministic cooked pipeline. Native docking tests
also exercise a module that writes the camera orientation into RGB.

# Native scene editor

Open a cooked 2D or 3D project, edit its authored transforms, then try the
result in a temporary ECS world. The [editor executable](NGIN.Editor.nginproj)
is optional. Both [standalone players](../../Examples/Engine.Scene/README.md)
can open the same saved document without linking the editor or its UI.

![The center pine selected in the native 3D editor](docs/viewport.png)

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

D3D12 is available on Windows. Omit `-NoBuild` after changing code, assets,
project manifests or the checkout location. **Save writes the source
scene under `Examples/Engine.Scene/content/`.** To keep the samples
unchanged, [work on a disposable copy](../../docs/guides/ngin-editor-workspace.md#compare-a-saved-scene-with-a-player).
The same guide explains how to pass other CLI snapshots or use
`--scene <path> --pack <path>` directly. Append `--2d` for a 2D file.

## Try a round trip

1. Select **Grove** in the hierarchy. Drag its red arrow and release. All
   three pines move together. Undo once, then redo.
2. Select **West pine** in the viewport. Enter a position, rotation or
   scale in the inspector. Save and click the reload arrow in **Hierarchy**.
   A reload starts new history at the saved pose.
3. Edit another value and undo it. Make an unsaved change and press **F5**.
   Move with the arrows, pause with **Space**, then hold an arrow and
   tap **F6** to advance one tick.
4. Stop with **F5** or **Esc**. The unsaved pose, history, selection,
   grid and camera return. Switch projects to try the orthographic view.
   Closing, switching or reloading a dirty document offers Save, Discard
   and Cancel.

| Input | Effect |
| --- | --- |
| Click a hierarchy row or mesh | Select by stable object ID. Empty space clears selection. |
| Drag a colored arrow | Translate on a world axis. The editor converts movement to parent space. |
| Click a field, type, Enter or Tab | Apply a local value. Tab advances to the next field. |
| Drag a field horizontally | Preview values and commit one command on release. Escape cancels. |
| Matrix / reset arrow | Edit the affine entries directly or restore the identity transform. |
| Ctrl+Z, Ctrl+Y or Ctrl+Shift+Z | Undo or redo a command. |
| Ctrl+S | Save the current document. |
| Right drag, middle drag, wheel | Orbit in 3D or pan in 2D, pan in either view, zoom. |
| F, G | Frame the selected mesh or scene, toggle the work grid. |
| F5, Space, F6 | Start or stop play, pause or resume, pause and advance one tick. |
| Arrows, W and S in play | Move the selected object along X, Y and Z. With no selection the first mesh moves. |

Rotation uses degrees and the local rotation matrix `Rz × Ry × Rx`. Sheared
or singular transforms fall back to matrix fields. A singular parent prevents
world-axis drags. Picking tests the indexed triangles in painter order for
2D and by depth for 3D. Transparent texture pixels still count as geometry.

## Ownership

- [NGIN.Editor](../../docs/guides/ngin-editor-commands.md) owns selection,
  edit history, hierarchy poses and guarded saves. It uses Scene and Base IO.
  It can run without an ECS world, window, GPU or UI.
- The [controller](src/Controller.cpp) owns the editable snapshot and
  constructs [NGIN.World](../../docs/guides/ngin-world.md) from current
  edits only during play. The preview runs the sample fixed-step movement
  system. Stopping destroys that world.
- The [display](src/Display.cpp) hosts the selected
  [renderer](../../docs/guides/ngin-renderer.md) and NGIN.UI on the same
  GPU target. Each window frame presents once. Only explicit verification
  and capture read pixels back. The inspector currently understands
  transforms and cooked mesh and texture metadata.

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

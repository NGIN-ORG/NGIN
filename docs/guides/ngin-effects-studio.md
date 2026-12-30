# Edit an effect with Flux Studio

From the checkout root in an x64 Windows developer PowerShell 7 session,
[build the development CLI](../contributing/building-ngin.md), then run

```powershell
$studio = './Examples/Editor.EffectsStudio/Open-Studio.ps1'
& $studio
```

The first launch stages the editor, the grove pack and three sample DLLs.
It records the SHA-256 digest of each local build for the editor loader.
Only use this launcher with sources you have reviewed. Close the editor
before restaging. To reuse the staged copies and recorded digests, run

```powershell
& $studio -NoBuild
& $studio -NoBuild -Scene spillway -Tab Graph
& $studio -NoBuild -Scene weld -Tab Budget
& $studio -NoBuild -Scene seeds -Single
```

The launcher copies each requested sample once to `build/m10-studio/work/`.
It reuses the saved copies on later launches. **Weld** and **Spillway**
open together by default. Choose `weld`, `spillway`, `seeds`, `dust` or
`burst` with `-Scene`. Use `-Document path/to/my.effect.json` to open
one existing source directly. Saving then writes to that actual file.
The grove scene and layout are separate from the effect.

## Review a change

1. Select **FX / weld**, then **Spatter**. The orange control below the
   preview plays the effect. The editor's main Play control runs the scene.
   Scrub the ruler, double-click the preview to play or pause and press the
   left or right arrow to step one tick. Hold Shift to step ten.
2. Drag the start marker or change **Start tick** to 90. Advance from 90
   to 91 to see the first births. The eye hides one emitter. **S** solos it.
   Hidden particles still simulate. **Original** compares against the
   version first opened in this workspace at the same tick, clears visibility
   overrides and locks editing. Press Escape to return.
3. Drag a slider to audition a value. Release to submit one undoable edit.
   Escape or a new document revision cancels the gesture. Click a number,
   type a replacement and press Enter for a precise change. Tab cycles fields.
   Use Up, Down or the wheel to nudge and Shift to multiply the step by ten.
   Ctrl+wheel scrolls a tall inspector.
4. Switch to **FX / spillway** and **Falls**. Double-click the opacity plot
   for **Graph**. Move a key horizontally for age and vertically for opacity.
   The first and last keys keep their ages. **Stack** edits the same curve.
   Output opacity uses normalized particle age, a smooth curve and gain.
   Click the curve node to cycle through compatible curves. Click the
   output name above it to cycle outputs if an emitter has several.
   **Earlier** changes update order where the compiler permits it.
5. **+ Copy** creates an emitter starting at the playhead with fresh emitter,
   module and output IDs. Curves and parameter references stay shared.
   Moving a shared key or changing Wind X affects every consumer.
6. Focus an effect view for Ctrl+Z, Ctrl+Y and Ctrl+S. Each file has its own
   playhead, selection and history. The host writes recovery data for
   committed unsaved edits. On reopening, resolve the recovery prompt
   before editing. The host checks for external source changes on save.

Drag the FX and Edit tabs using the editor's docking controls. Reopen
them through **Window → Effects**. To inspect the same saved file in
a different tool, close the editor and run `& $studio -NoBuild -Mode Inspect
-Single`. This loads only the domain and Gauge rate inspector. Use the
wheel or +/− on each row. `-Mode Both` adds **Window → Effects → Review
rates** to Flux Studio.

## Diagnose missing particles

Start from an unmodified weld. Right-click the Spatter lane for **Budget**.
Enter **52** slots. At tick 112 there are 52 alive, 492 requested and
379 rejected. Over 240 ticks the emitter loses 809 of 1,056 requests.
Red segments locate those ticks. **Fit peak demand** chooses 259 slots for
this clip. Undo once to restore the pressure. The native runtime's seeded
lifetimes differ from the [browser study](../plans/m10/editor.md).

The timeline shows occupancy relative to each pool. **Budget** uses a
second replay with extra headroom to estimate peak demand if the current
pool is full. A constrained replay can only give a lower bound. External
gameplay events can raise demand. Particle data estimates one CPU array.
**Bounds** covers the selected visible strokes, and **Overlap** highlights
overlapping draws in this preview. Neither measures GPU cost.

## Run the saved edit in Effects Lab

Stage the [cooker and player](../../Examples/Engine.EffectsLab/README.md)
once, then press Ctrl+S with the edited effect in focus. From the repo root
run the following commands. Repeat the last three after saving a change.

```powershell
./Examples/Engine.EffectsLab/Stage.ps1
$lab = './build/players/Engine.EffectsLab/stage/bin/Engine.EffectsLab.exe'
$program = ./Examples/Editor.EffectsStudio/Export-Effect.ps1 -Scene weld
& $lab --scene weld --program $program --tick 112
```

The export script reads `build/m10-studio/work/weld.json` and replaces
`build/m10-studio/programs/weld.fx` on success. Use `-Document` for your own
saved source and `-Destination` to choose a different .fx file. A recovery
sidecar blocks export. An in-progress drag exists only in the view.
Lab keeps the scene selected with `--scene` and loads the cooked program
supplied with `--program`.

## Extension boundaries and verification

[FluxDomain](../../Examples/Editor.EffectsStudio/Domain.cpp) owns the
`fx.system` v2 codec, validation, cook and semantic commands.
[FluxStudio](../../Examples/Editor.EffectsStudio/Studio.cpp) and
[GaugeInspector](../../Examples/Editor.EffectsStudio/Gauge.cpp) are
independently loadable views. Each depends on the domain. The host owns
the files, history, docking and command authorization. See the
[extension SDK](ngin-editor-extensions.md) and [effects format](ngin-effects.md).

Use `document.list` to identify the open files. Read `fx.describe` for
stable source IDs and `fx.snapshot` for a replay at a chosen tick.
When multiple files are open, send the opaque `target` with reads and both
`target` and `baseRevision` with writes. Discover the command schemas
through the catalog. For example, preview `fx.output.bind.preview` with
emitter `"27"`, output `"34"` and curve `"10"`. Inspect the returned diff,
then use the new revision to invoke `document.commit` or `document.cancel`.
`document.cook` returns the committed program in memory. `document.save`
requires separate authorization. Playback and layout stay local.

After staging both the editor and Effects Lab, run

```powershell
& $studio -External -Frames 3
python -I Examples/Editor.EffectsStudio/tests/StudioAgent.py
& $studio -External -NoBuild -Tab Graph -Scene spillway -Capture build/m10-studio/graph.ppm
```

`-External` copies the consumers, two samples and public SDK headers into
an isolated temporary source tree. It builds with Ninja, runs the plugin
CTest and launches the staged host after checking its digest. It prints
the temporary source and build paths. The MCP test makes private file
copies and checks permissions, both targets, command parity, invalid
edits, undo and redo, export and recovery across a tool change.

The dock previews the shared CPU simulation at 60 ticks per second on an
orthographic software canvas. Its illustrated sets, streaks, ribbons, mesh
symbols and mist simplify the presentation. Use Lab for camera, depth,
blending and GPU evaluation. The graph edits one opacity expression with
fixed topology. The dock bounds preview work to 4,194,304 slot-ticks per
replay, 65,536 visible strokes and approximately 24 million raster visits.
If a clip exceeds a limit, lower capacity, reduce size or solo an emitter
as appropriate. Authoring limits are independent of these preview limits.

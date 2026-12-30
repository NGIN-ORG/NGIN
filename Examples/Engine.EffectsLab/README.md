# NGIN Effects Lab

## Edit and play

Open a scene in a Windows developer shell. The launcher cooks the clips
and stages the player and preview. It accepts `Weld`, `Spillway`, `Seeds`,
`Dust`, `Burst` and `Shower`.

```powershell
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Spillway -Api d3d12
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Shower -Api d3d12 -NoBuild
```

In Edit, select an emitter in the hierarchy. Move it, change its tint,
undo, redo or save. Each committed edit replays the shot to the authored
tick. F8 shows the diamond markers on the editing grid. The clip's
emitter IDs are the stable IDs of those markers. The shower uses a second
range starting at 100000. Removing a marker disables that emitter and
incoming contact events. Rotation and scale transform velocity and the
axis-aligned bounds of the launch box. The spillway's child splash marker
is an offset from impact. Procedural scenery and the continuous sheet of
water belong to the backdrop. Adding an unrelated mesh or duplicating a
marker does not define another emitter. Edit the clip in Effects Studio
to change its modules, curves or outputs.

F5 starts the same player, including the tour or compute workload chosen
by the document. F7 pauses the host, F6 advances one fixed tick and F5
returns to Edit. In Play, the lab's Space key separately holds the clip
for orbiting. The number keys for switching clips apply only to the
standalone shortcut mode. To play a saved edit outside the editor use

```powershell
./build/players/Engine.EffectsLab/stage/bin/Engine.EffectsLab.exe --document Examples/Engine.EffectsLab/content/spillway.scene.json
python -I Examples/Engine.EffectsLab/TestEditor.py d3d12
```

The test uses temporary copies. It checks project Play, camera movement,
paused stepping, stop, undo/redo and saved edits in an offscreen player.
The [optional stage renderer](../../Packages/NGIN.Renderer.EffectStage/README.md)
can also be selected by products outside Effects Lab.

## Windows review

From the checkout in PowerShell 7, reuse the staged Windows programs.

```powershell
$review = './Examples/Engine.EffectsLab/Review.ps1'
& $review Studio
& $review Gauge
& $review AfterHours
& $review Rowan
& $review Spillway
& $review Burst
```

Choose one at a time. The launcher also accepts `Weld`, `Seeds`, `Dust`
or `Shower`. Add `-Capture build/m10/review.ppm` to save a single image.
See the [studio workflow](../../docs/guides/ngin-effects-studio.md),
[After Hours circuit](../Engine.AfterHours/README.md#inspect-a-weld)
and [Rowan Mere trail](../Engine.Meadow/README.md) for staging instructions
and controls. The launcher opens the saved working copies in Studio or
Gauge. Lab opens the authored scene with staged effect programs.
Use the studio export command to audition saved clip edits.

## Build the lab

Run from the root of the checkout in an x64 Windows developer PowerShell.
Use the [development CLI](../../docs/contributing/building-ngin.md).
The stage script cooks the five source clips separately before staging
the native player. Keep the whole stage directory together.

```powershell
./Examples/Engine.EffectsLab/Stage.ps1
$lab = 'build/players/Engine.EffectsLab/stage/bin/Engine.EffectsLab.exe'
& $lab --scene weld --glass
& $lab --scene spillway --pole --tour --backend vulkan
& $lab --scene burst --split
& $lab --scene seeds --2d
& $lab --scene dust --tick 13
```

Select 1–5 for welding, water, seeds, impact dust and an industrial burst.
Orbit with the right mouse button, pan with A and D, zoom with W and S or
the wheel. Space pauses. Arrows step. R restarts and T toggles the orbit.
V renders a second camera using the same fixed tick. F switches to an
orthographic drawing plane. O disables the layer, C shows coverage,
G inserts a non-refracting glass pane, P toggles the moving occluder
and F3 cycles diagnostics. Escape exits.

Pass `--program FILE.fx` to replace the effect while retaining the selected
stage. The player reads cooked inputs only. The lab scene geometry,
camera, torch glow and falling water sheet belong to the example.
The [optional particle layer](../../Packages/NGIN.Renderer.Effects/include/NGIN/Renderer/ParticleLayer.hpp)
receives a read-only stream and camera parameters. It has no document,
scene, physics or editor dependency.

## Reproducible captures

```powershell
& $lab --tick 112 --glass --width 1440 --height 810 --capture build/m10/weld.ppm
& $lab --scene spillway --tick 0 --frames 60 --stride 2 --capture build/m10/water.ppm
& $lab --scene weld --width 2560 --height 1440 --benchmark 300
python -I Examples/Engine.EffectsLab/TestPlayer.py --backend d3d12 --validation
```

A capture contains consecutive binary PPM images. Benchmark mode has
32 warm-up frames, skips presentation and waits for each submitted frame.
It reports CPU wall time and completed GPU timestamp intervals where
available. Compare `--off` at the same camera and resolution. A GPU
validation run and a benchmark should be separate processes.

## Compute experiment

```powershell
& $lab --scene burst --sparks 65536 --provider compute --split
& $lab --scene burst --sparks 65536 --provider compute --no-compute
& $lab --sparks 65539 --limit 5249 --emitters 256 --check-gpu --tick 91 --validation --capture build/m10/check.ppm
& $lab --scene burst --sparks 65536 --provider analytic --tick 40 --hold --width 2560 --height 1440 --benchmark 80
```

`--sparks N` adds a collision-free, additive [grinding shower](content/shower.effect.json)
to the selected clip. Counts range from 1 to 1,048,576. The CPU resolves
launch inputs once from the cooked burst. `--emitters 1..256` divides the
same total request count among launch batches. The compute path marks
active births, scans local ranks and block offsets, evaluates the motion
and writes a bounded indexed indirect draw. The same compacted records
feed both cameras. `--limit` caps this output in stable birth order.
The provider is scoped to the shower. The other emitters continue to run
the stateful CPU solver, including contact events.

Use `--provider analytic` for the CPU trajectory reference or `--no-compute`
to force the same path as a provider fallback. `--check-gpu` stalls for a
diagnostic readback and compares counters, ordered IDs, colour, age and
positions. Run this outside benchmarks. `--hold` fixes the tick in
offscreen mode. Timings then cover repeated evaluation and drawing of a
known load. Startup, launch batching and simulation advance are excluded.
The HUD's sample count covers CPU draw records across views. Indirect
counts are read only in diagnostic mode.

## Compare mist and density

Press H or add `--half` for half width and height soft particles.
The upsampler weights neighbouring samples by the difference in opaque
depth. Spray, sparks, the water sheet and the moving pole stay full size.
Soft particles then compose before the other particles, losing exact
interleaving. The default keeps them together and sorts by depth.

In the stock **burst**, B cycles through sprites, a live 32³ density
grid, interpolated volume keys and a fixed-plane flipbook.
RMB orbit is particularly revealing at the side of the plume.
The two cached variants build 31 keys at eight-tick intervals on first
use. This is a lab comparison with a known four-second clip. It has no
external bake step. Alternate programs can use the sprite and half paths.
Glass, coverage and orthographic drawing switch the density comparison
back to sprites while active. B restores a perspective comparison.

```powershell
& $lab --scene spillway --pole --tour --half
& $lab --scene burst --volume grid --split
& $lab --scene burst --volume baked --tick 54
& $lab --scene burst --volume flipbook --yaw 1.69
python -I Examples/Engine.EffectsLab/TestGlass.py
```

## Reproduce the measurement runs

The Windows runner expects the staged Release player. Each invocation
replaces that group's logs under `build/m10/performance`. The paired
group alternates order. `Routes` runs 5,400 and 108,000 simulation ticks
as fast as possible. A trace uses `-1` for missing GPU intervals.
It samples process graphics budget usage every 120 frames and on the last
frame. Working set includes the engine, graphics driver and benchmark
bookkeeping. Neither is a precise allocator breakdown.

```powershell
./Examples/Engine.EffectsLab/Measure.ps1 -Mode Pairs
./Examples/Engine.EffectsLab/Measure.ps1 -Mode Variants
./Examples/Engine.EffectsLab/Measure.ps1 -Mode Routes
python -I Examples/Engine.EffectsLab/Report.py
```

Use `-Pairs 1 -Frames 240 -Directory build/m10/quick` for a short run.
Pass that same directory to `Report.py`. It checks full frame sequences,
matching binary digests, matching ticks and empty controls before computing
paired differences. CPU samples count submitted records before the volume
replacement and exclude indirect draws. Birth and event losses refer to
the stateful clip only. Audit a shower separately with `--check-gpu`.

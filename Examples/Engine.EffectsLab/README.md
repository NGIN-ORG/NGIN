# NGIN Effects Lab

Run from the root of the checkout in an x64 Windows developer PowerShell.
Use the [development CLI](../../docs/contributing/building-ngin.md).
The stage script cooks the five source clips separately before staging
the native player. Keep the whole stage directory together.

```powershell
./Examples/Engine.EffectsLab/Stage.ps1
$lab = 'build/m10/lab/stage/bin/Engine.EffectsLab.exe'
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

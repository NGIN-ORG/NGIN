# Portable effects

[NGIN.Effects](../../Packages/NGIN.Effects/NGIN.Effects.nginpkg) exports
a standalone C++23 interface library. Reference the default package export
in a project or link the CMake target `NGIN::Effects`. A tool includes
`<NGIN/Effects/Compiler.hpp>`. A player needs only
`<NGIN/Effects/Runtime.hpp>`. Neither requires a window or editor.

## Cook a program

Run from the repository root in PowerShell with a Windows x64 toolchain.

```powershell
cmake -S Examples/Engine.Effects -B build/m10/effects -G "Visual Studio 17 2022" -A x64
cmake --build build/m10/effects --config Release
ctest --test-dir build/m10/effects --output-on-failure -C Release
New-Item -ItemType Directory -Force build/m10/programs | Out-Null
foreach ($effect in "weld","spillway","seeds","dust","burst") {
    & build/m10/effects/Release/EffectCook.exe --cook Examples/Engine.Effects/content/$effect.effect.json build/m10/programs/$effect.fx
    if ($LASTEXITCODE) {throw "Cook failed for $effect"}
}
```

The [weld source](../../Examples/Engine.Effects/content/weld.effect.json)
shows all required fields. The v2 provider uses a closed JSON vocabulary.
Start at tick zero. An emitter births at ticks greater than `startTick`
through `endTick` inclusive. `burst` counts births at the first active
tick. `rate` adds integer credits per second. An emitter with end tick
zero has no automatic births. `duration` limits the authored emission
interval to 3,600 ticks. Simulation can continue to let the particles die.

- Encode IDs and the positive seed as decimal strings representing unsigned
  32-bit values. IDs are unique across all records in a document. Zero
  denotes an unconnected optional input. Labels use 1–64 ASCII letters,
  digits, spaces, underscores, dots or hyphens. Escapes are unsupported.
- Use metres for position, metres per second for velocity, seconds for
  physical coefficients and ticks at 60 Hz for time. Box `extent` and
  `spread` are componentwise half-widths. Y points up. Linear RGB, HDR
  power, diameter, gain and a smooth normalized-age opacity curve belong
  to each output. Multiple outputs can share a particle stream or curve.
- Gravity accelerates downwards, drag approaches its velocity input and
  flutter adds lateral acceleration. A scalar multiplier can drive gravity
  or flutter. The parameter value is a three-component vector, with
  scalar data stored in X and zeros elsewhere. Bounce must come last.
  `onContact` names a child emitter. Cycles, zero child bursts and fan-out
  above 4,096 descendants at any one generation are rejected.
- The [validator](../../Packages/NGIN.Effects/include/NGIN/Effects/Validation.hpp)
  checks references, order, finite values and hard bounds. Use at most 64
  emitters, 64 parameters and 64 curves. A pool reserves its declared
  capacity. The entire program allows 1,048,576 slots. Each emitter
  allows 16 updates and eight outputs.

`ParseSource`, `EncodeSource`, `Cook` and `LoadProgram` throw diagnostics
on invalid data. Unknown fields and duplicate IDs fail closed. Cooking
maps the vocabulary to fixed opcodes, compact arrays and little-endian
32-bit words. A checksum detects accidental damage. Canonical lowercase
hex in an `ngin.fx2` JSON envelope makes the bytes portable through the
editor's object transport. Keep the payload exactly as emitted. A final
line ending is allowed. Source and cooked object each have a 128 KiB cap.
The cooker validates a complete artifact before publishing through a
temporary sibling. The source and output must name different files.

This format stays separate from scene files and asset packs.
[Embers v1](../../Examples/Editor.Effects/README.md) retains its own
integer clock, coordinate conventions and replay semantics.

## Replay a cooked program

```powershell
build/m10/effects/Release/EffectReplay.exe build/m10/programs/weld.fx 112
```

At tick 112 the spatter emitter reports 492 requests, 255 alive, 237 retired
and zero lost. The interaction study used a different generator. Keep its
counts separate from the native control.

```cpp
auto program = NGIN::Effects::LoadProgram(cookedBytes);
NGIN::Effects::Instance instance(program);
instance.Seek(112);
auto checkpoint = instance.Capture();
auto view = instance.Publish();
instance.Step();
instance.Restore(checkpoint);
```

The instance owns a copy of the validated program. `State()` borrows
storage until the next mutation. `Publish()` copies a frame to give a
reader independent lifetime. Read once and share that immutable snapshot
across cameras. `Capture()` copies live records and pending events into
an in-memory checkpoint. Keep the number of copies bounded. A checkpoint
requires a matching simulation fingerprint and field revision. Curve and
output edits preserve simulation. Changes to schedule, forces or seed
invalidate it. No checkpoint is persisted in the gameplay save.

The CPU reference retires before admitting births. Overflow drops new
requests. The emitter still advances its ordinal for each lost request.
A counter-based random sample chooses launch coordinates, velocity and
lifetime in the range 74–100% of the authored value, rounded to the closest
tick with minimum one. Inspect requested, retired and rejected separately.
`EvaluateBallistic` computes a closed-form position from a birth snapshot
for motion with constant acceleration only.

## Bridge a completed World tick

Consumers already linking `NGIN.World` can include
`<NGIN/Effects/WorldAdapter.hpp>` and call
`NGIN::Effects::AdvanceWorld(instance, world, events, fields)` once per
completed tick. Start both clocks together. Use `World::Step()` to access
each intermediate state if catching up. Missing and duplicate ticks fail
before mutation. A game can omit the effects package entirely. Emissions
never feed events back into gameplay.

To reproduce the test with the real World implementation, start in an
x64 Visual Studio developer PowerShell with LLVM and Ninja available.

```powershell
cmake -S Examples/Engine.Effects -B build/m10/fxworld -G Ninja -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=Release -DNGIN_EFFECTS_WORLD_REPLAY=ON
cmake --build build/m10/fxworld --parallel 3
ctest --test-dir build/m10/fxworld --output-on-failure
```

The [route](../../Examples/Engine.Effects/tests/Route.hpp) uses an owned
scene and the same velocity schedule as Engine.Replay. The control builds
without the effects package. Its 600 World ticks and 23 event records
are compared with a linked but disabled run and two active runs at
different densities, including simultaneous events, owner removal and
producer generation changes. The test compares canonical transforms,
game state and ordered events on each tick within the active binary and
compares cumulative hashes against the independent control.

## Wind, terrain and contact events

`Advance(TickInputs)` accepts one immutable input snapshot per tick. The
instance borrows the input span only during the call. Use an additive wind
velocity in metres per second, an infinite ground plane, and optionally
up to sixteen bounded collision patches. Each plane has height
`ground + slopeX*x + slopeZ*z`. Patches include minimum X and Z edges and
exclude maxima, letting adjacent tiles share a seam. The solver intersects
the tick segment against the top surface of each patch and keeps the first
hit. It supports one bounce per tick. It does not trace curved motion,
vertical walls or arbitrary physics shapes.

Submit at most 1,024 external events each tick. The instance orders them by
producer, generation and sequence, rejecting duplicate keys before mutation.
The target emitter applies its origin relative to the event position. A
nonzero event count overrides the emitter's burst. Random variation for
that event depends on its key, tick, emitter and local ordinal. Each
particle's first contact can also raise one child request. The next tick
delivers up to 1,024 ordered contact events before external requests and
continuous births. Inspect `Frame::rejectedEvents` for lost contacts and
`EmitterState::rejected` for excess births.

After submitting external fields or events, keep a tick tape. Exact replay
requires resetting or restoring a checkpoint with the same field revision
and then replaying the recorded inputs. Plain `Seek` deliberately fails in
this case. The [runtime tests](../../Examples/Engine.Effects/tests/Runtime.cpp)
split a terrain tile during a gust, sweep a 240 m/s impact through a 2 cm
strip and restore a pending splash. They also saturate the event queue and
recover exactly the admitted children.

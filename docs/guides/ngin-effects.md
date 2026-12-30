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

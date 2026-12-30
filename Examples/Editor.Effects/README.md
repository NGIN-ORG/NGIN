# Embers

This example has one effect document, two independently loadable views
and a player that can cook and replay the document without the editor.
Copy this directory and the SDK include directory to build it externally.

| Product | Owns | Needs at launch |
| --- | --- | --- |
| `StudioDomain` | `studio.effect` validation, command handlers, cooking and the version 1 curve service | Editor host |
| `ReelTimeline` | Sprite preview, transport, rate, origin and glow envelope | Host and `StudioDomain` |
| `DetailStack` | Numeric control stack and two glow presets | Host and `StudioDomain` |
| `EffectPlayer` | Source-to-program cook and fixed-step replay | Source or cooked JSON |

## Run outside the editor

Use the same x64 Visual Studio developer shell, Clang toolchain and
Release runtime as the editor. From this example directory run the following
in PowerShell. Set `$sdk` to the directory containing `NGIN/Editor/Extension.hpp`.

```powershell
cmake -S . -B out -G Ninja -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=Release "-DNGIN_EDITOR_SDK=$sdk"
cmake --build out
ctest --test-dir out --output-on-failure
./out/EffectPlayer.exe --cook content/embers.effect.json out/embers.program.json
./out/EffectPlayer.exe out/embers.program.json
```

The cook requires a new output file. For a player-only build pass
`-DNGIN_EDITOR_SDK=` and omit the test step. The example player prints
a JSON record for each of three simulation ticks. The shipped seed yields
the following results on the tested Windows build.

| Tick | Live particles | Dropped | State digest |
| ---: | ---: | ---: | --- |
| 0 | 0 | 0 | `f7bc597e8674eb72` |
| 60 | 30 | 0 | `63816b3f91765625` |
| 240 | 63 | 0 | `8a7831d57262d707` |

## Use the editor

Select the trusted domain DLL and either or both UI DLLs at startup.
The host accepts one `--extension ABSOLUTE_DLL SHA256` pair per library
and `--document studio.effect ABSOLUTE_FILE`. Work on a copy of
[the ember source](content/embers.effect.json) to preserve the control.
Removing both views leaves document operations available to a granted
client when the host exposes extensions.

- In **Embers**, Space toggles playback. Drag the time ruler to scrub
  and pause. Left and Right step one tick, or ten with Shift. The
  turquoise diamond moves the origin. The lower rail controls particles
  per second. Releasing a drag proposes and commits one change.
- Open **Glow envelope** from the Effects submenu of Window. Drag the
  peak horizontally to move maximum brightness through the lifespan.
- **Emitter stack** accepts the wheel or plus and minus buttons. Hold
  Shift for steps of ten. **Flare** and **Bloom** lower to the shared
  peak field through `studio.effect.curve` version 1. Removing this view
  leaves the result usable in the other view and in the player.

To reproduce a change headlessly, issue `studio.effect.rate.preview`
with `{"emitter":"9","particlesPerSecond":48}`. Inspect the proposed
document with `document.state` and use `document.commit` or
`document.cancel`. Undo and redo with `document.undo` and
`document.redo`. Save with `document.save`, then compare the object
returned by `document.cook` with the offline cook of the saved source.
Use `studio.effect.snapshot` with `{"tick":60}` to check the edited live
count of 48. The timeline's play, rewind and seek actions are view-local.

## Limits

The version 1 example accepts a strict 16 KiB JSON subset with literal
ASCII keys, integer values and the ordered modules `spawn`, `update`
and `sprites`. It has one emitter, ID 9, and a positive 32-bit signed seed.
Rate ranges from 0 to 120 per second, maximum lifetime from 12 to 240
ticks, wind from −60 to 60, lift from 0 to 120, spread from 0 to 60, and
peak brightness from 5 to 95 percent of lifetime. The CPU reference uses
60 ticks per second and replays from reset through at most four seconds.
It drops new spawns above 192 particles and removes particles leaving
the bounds of ±128 horizontally and ±96 vertically.

The digest covers live simulation state, including the random stream and
overflow count. The glow envelope affects only display. The CPU canvas
adds light in a flat preview, in birth order, without scene depth.
On hosts without image upload it draws marks for each sprite instead.
Integrating effects with scene placement, collision, GPU simulation or
world rendering requires a separate runtime contract.

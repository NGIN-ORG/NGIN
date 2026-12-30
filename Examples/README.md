# Examples

The examples are executable documentation. Each one demonstrates a small,
current path through the project system or an NGIN library.

## Learning path

| Step | Example | What it adds |
| --- | --- | --- |
| 1 | [Hello.Native](Hello.Native) | Plain C++ application and CLI workflow |
| 2 | [Hello.Hosted](Hello.Hosted) | `NGIN.Core` host, module, and staged config |
| 3 | [Hello.Reflection](Hello.Reflection) | Package-provided reflection generation |
| 4 | [Hello.ECS](Hello.ECS) | Entity-component storage and scheduling |
| 5 | [Hello.Analyzer](Hello.Analyzer) | Clang-Tidy package action |
| 6 | [Hello.Formatter](Hello.Formatter) | Clang-Format checks and edits |
| 7 | [NGIN.UI.Gallery](NGIN.UI.Gallery) | Standalone UI controls and features |
| 8 | [NGIN.UI.Gallery.Hosted](NGIN.UI.Gallery.Hosted) | The same UI through `NGIN.Core` |
| 9 | [Hello.Benchmark](Hello.Benchmark) | Executable registration through `ngin benchmark` |
| 10 | [Hello.Plugin](Hello.Plugin) | Loadable Plugin library artifact without runtime activation |
| 11 | [Hello.IO](Hello.IO) | Async application setup, file I/O, loopback TCP, and cancellation |
| 12 | [Hello.Graphics](Hello.Graphics) | Native Vulkan and D3D12 GPU culling, indirect draws and readback |
| 13 | [Graphics.Harbor](Graphics.Harbor) | A 3D camera tour with sun shadows, water reflections and streamed materials |
| 14 | [Engine.Forest](Engine.Forest) | A playable forest, editable voxels, native input and switchable simulation plugins |
| 15 | [Engine.Replay](Engine.Replay) | Fixed-step headless simulation and replay comparison |
| 16 | [Engine.Scene](Engine.Scene) | Independent 2D and 3D players for editable scenes |
| 17 | [Engine.Woodland](Engine.Woodland) | Mosslight, an editable woodland platformer with a headless route |
| 18 | [Engine.Mixed](Engine.Mixed) | Shared assets and mixed rendering with two cameras, outlines and GPU inspection |
| 19 | [Engine.Meadow](Engine.Meadow/README.md) | Alder Reach, native play, editable assets, deterministic replay and the River Tarn lighting flight |
| 20 | [Engine.Quay](Engine.Quay/README.md) | Pier 07, a wet harbor walk with a working door, moving lamp, glass and planar reflections |
| 21 | [Engine.Effects](../docs/guides/ngin-effects.md) | Cook a seeded clip and replay impact events without graphics |
| 22 | [Editor.EffectsStudio](../docs/guides/ngin-effects-studio.md) | Two independent tools and shared agent commands |
| 23 | [Engine.EffectsLab](Engine.EffectsLab/README.md) | Play and compare the same clips in 2D and 3D |

Start UI development with [NGIN.UI.Settings](NGIN.UI.Settings). It mounts the same
component tree in a desktop window and an engine-owned frame.

[NGIN.UI.MultiPage](NGIN.UI.MultiPage) demonstrates a smaller hosted,
service-driven UI application. [Hello.GameOfLife](Hello.GameOfLife) combines
NGIN.UI and NGIN.ECS in a larger interactive example.

## Common commands

From the repository root:

```bash
ngin validate --project Examples/Hello.Native/Hello.Native.nginproj
ngin build --project Examples/Hello.Native/Hello.Native.nginproj --configuration Debug
ngin run --project Examples/Hello.Native/Hello.Native.nginproj --configuration Debug
```

Replace the project path with the example you want. Examples that require an
external tool or platform dependency say so in their README.

Generated output belongs under `build/` and is not part of the example source.

The gallery executable and its shared project both declare NGIN.UI. Building
the executable resolves those requirements together. To inspect the exact
selected release, run this from the repository root.

```sh
ngin package lock --project Examples/NGIN.UI.Gallery/NGIN.UI.Gallery.nginproj --output build/gallery.lock
ngin package verify-lock --project Examples/NGIN.UI.Gallery/NGIN.UI.Gallery.nginproj --lock build/gallery.lock
```

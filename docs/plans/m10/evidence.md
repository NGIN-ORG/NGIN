# What the current engine can prove

30 December 2026 · Windows x64 · Source baseline `b0f8801` · [Embers journal](../../journal/m910.md)

## 189 alive can hide 228 missed births

We ran the existing Release [EffectPlayer](../../../Examples/Editor.Effects/Player.cpp)
without a window. Every case used a fresh program path. We kept the original
[source](../../../Examples/Editor.Effects/content/embers.effect.json) untouched.
The executable SHA256 starts with `73699c02f3ca2503`. These are native CPU
observations. The design prototype has its own illustration.
The [retained run record](../../journal/m100/embers-windows.json) includes
all three snapshots per successful run and full program and input hashes.

| Run | Cook SHA256 prefix | Alive at tick 60 | Alive at 240 | Dropped by 240 | State digest at 240 |
| --- | --- | ---: | ---: | ---: | --- |
| Original | `783eb7e51239` | 30 | 63 | 0 | `8a7831d57262d707` |
| Peak 24 → 85 | `7a0eef0c5ff5` | 30 | 63 | 0 | `8a7831d57262d707` |
| Pressure | `f4a6a51875e2` | 120 | 189 | 228 | `40156c49cd921794` |
| Repeat pressure | `f4a6a51875e2` | 120 | 189 | 228 | `40156c49cd921794` |
| Rate 121/s | Rejected, no file created | — | — | — | — |

**One visual edit.** Changing peak glow changes the program bytes. All three
sampled state digests agree because glow lives in presentation. This is a
useful test for invalidating the image while retaining a valid simulation
checkpoint. A digest alone cannot catch a broken glow shader.

**One overloaded emitter.** With 120 births/s for four seconds, 480 births
were requested. Of those, 252 were admitted, 63 had since retired and 189
were left. A meter showing 189/192 at the playhead would hide almost half
of the requested work being rejected. Show live, capacity and rejected
births over a named interval. Keep render culling separate.

**A subtle replay hazard.** In [State::Step](../../../Examples/Editor.Effects/Effect.hpp#L168),
the capacity check runs before consuming random samples. A drop therefore
changes which random samples *subsequent* requests see. Same seed and same
inputs replay correctly today. Comparing different quality caps by ordinal
would be misleading. For a new format, key random samples by the requested
birth ordinal and channel. Preserve the v1 player as a control.

### Repeat from the repository root

Use PowerShell 7 with the [Effects sample staged](../../guides/ngin-editor-extensions.md#try-the-samples).
This writes only scratch data. The final negative test intentionally
exits the player with an error. Compare payload bytes and snapshots.

```powershell
$ErrorActionPreference='Stop'
$player='build/editor/extensions/EffectPlayer/stage/bin/EffectPlayer.exe'
$source='Examples/Editor.Effects/content/embers.effect.json'
$work = New-Item -ItemType Directory -Path "build/m100/study-$([guid]::NewGuid().ToString('N'))" -Force
$control=Get-Content -LiteralPath $source -Raw
foreach ($variant in 'original','peak','pressure','pressure-repeat','invalid') {
    $p=$control|ConvertFrom-Json
    if($variant -eq 'peak') {$p.peak=85}
    if($variant.StartsWith('pressure')) {$p.particlesPerSecond=120; $p.lifeTicks=240; $p.wind=0; $p.spread=0; $p.lift=16; $p.y=0}
    if($variant -eq 'invalid') {$p.particlesPerSecond=121}
    $file=Join-Path $work "$variant.json"
    $out=Join-Path $work "$variant.program"
    $p |ConvertTo-Json -Compress|Set-Content -LiteralPath $file -Encoding utf8NoBOM
    if($variant -eq 'original') { $file=$source }
    &$player --cook $file $out
    if ($variant -eq 'invalid') { if(!$LASTEXITCODE -or (Test-Path -LiteralPath $out)) {throw 'Invalid rate accepted'}; continue }
    if ($LASTEXITCODE) {throw 'Cook failed'}
    $result=& $player $out
    if ($LASTEXITCODE) {throw 'Player failed'}
    "$variant $((Get-FileHash $out).Hash.Substring(0,12)) $result"
}
$work.FullName
(Get-FileHash $player).Hash
```

## What crosses the boundary into M10

| Existing evidence | Consequence for design |
| --- | --- |
| [World](../../../Packages/NGIN.World/include/NGIN/World/World.hpp#L28) advances at 60 Hz with up to eight catch-up steps and retained backlog. [Engine Runtime](../../../Packages/NGIN.Engine/include/NGIN/Engine/Runtime.hpp#L42) uses 120 Hz, sixteen steps and drops excess whole steps. | Name the time source explicitly. For the first scene use completed World ticks and stable event sequence numbers. Advancing once per runtime callback risks doubling emission and losing events during hitches. |
| [Engine.Replay](../../../Examples/Engine.Replay/README.md) compares transforms in two worlds for 600 ticks. [World::Snapshot](../../../Packages/NGIN.World/include/NGIN/World/World.hpp#L20) contains mesh presentation state. | Reuse that route. Add an independent record of authoritative events and state. A matching render snapshot alone cannot establish gameplay equivalence. |
| [Embers v1](../../../Examples/Editor.Effects/README.md#limits) is a strict, single-emitter, 16 KiB source with fixed stages, 60 Hz replay, 192 slots and a 240-tick interval. Its clock and integer units belong to that example. | Retain its golden results. Put any conversion behind explicit version and unit checks. No silent reinterpretation of preview pixels as metres. |
| [SDK](../../../Packages/NGIN.Editor/include/NGIN/Editor/Extension.hpp) supplies commands, placements, typed views and versioned services. [ExtensionDocument](../../../Tools/NGIN.Editor/src/ExtensionDocument.cpp) owns one 128 KiB JSON object per session and stores snapshots. [ExtensionUI](../../../Tools/NGIN.Editor/src/ExtensionUI.cpp) copies bounded RGBA8 images. | Multi-document routing, targeted revisions, background work and a GPU preview lifetime need host support. Large compiled programs should travel by artifact handle, outside the UI document channel. |
| [Command dispatcher](../../../Tools/NGIN.Editor/src/Commands.cpp) and [MCP guide](../../guides/ngin-editor-automation.md#add-an-extension) already handle discovery, edit permissions, leases, deduplication and cancellation. | Extend document addressing and the schema for typed edits. Preserve the same command IDs for both vendor views. No effect parser in Python. |
| [PackView](../../../Packages/NGIN.Assets/include/NGIN/Assets/Pack.hpp) exposes meshes and textures. [RenderGraph](../../../Packages/NGIN.RenderGraph/include/NGIN/RenderGraph/RenderGraph.hpp) schedules passes, resource access and timings. | Trial a separately cooked artifact staged by the application. An additional NGAP entry type or scene reference needs a format decision and migration coverage. Runtime effects and graph scheduling have distinct owners. |
| [Graphics](../../../Packages/NGIN.Graphics/include/NGIN/Graphics/Graphics.hpp#L150) exposes compute, indirect dispatch, indexed indirect-count draws and queue synchronization. [Device information](../../../Packages/NGIN.Graphics/include/NGIN/Graphics/Types.hpp#L113) reports queue aliasing and timestamp support. | Prototype with existing primitives first. Separate logical queues can alias. Test single-queue correctness and timestamps before claiming overlap. |
| [After Hours](../../../Packages/NGIN.Renderer.Interior/src/Renderer.cpp#L641) calls [SortedTransparency](../../../Packages/NGIN.Renderer.Lighting/include/NGIN/Renderer/Transparency.hpp). That helper orders whole items and assumes one contiguous layer per item. | A smoke cloud straddling a pane has fragments on both sides. A single item key cannot place them all correctly. Use a split reference for that test. |
| [Graphics formats and blend descriptions](../../../Packages/NGIN.Graphics/include/NGIN/Graphics/Types.hpp) expose a premultiplied flag per colour target. The [Vulkan pipeline](../../../Packages/NGIN.Graphics.Backend.Vulkan/src/Pipeline.cpp#L195) uses one and one-minus-source-alpha. | Independent blending support alone does not supply generic weighted accumulation and revealage. Prove the required factors, formats and depth access on both backends before adopting weighted transparency. |
| [Post-processing](../../../Packages/NGIN.Renderer.PostProcessing/include/NGIN/Renderer/Display.hpp#L39) expects a per-camera step following temporal resolve. | Decide where each effect joins HDR and motion history per pipeline. Keep exposure, tone mapping and presentation owned by the view. |

This audit establishes integration points. It does not measure a GPU particle
implementation. The [original replacement tests](../m910/third-party.md)
remain regression requirements.

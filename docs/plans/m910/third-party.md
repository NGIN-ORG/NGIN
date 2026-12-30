# Three tests for a genuinely replaceable editor

M9.10.0 · Proposed acceptance cases for the [architecture](architecture.md).
The controls link to the M9.9 snapshot. See the [implementation results](../measurements/m910-review.md) for coverage through M9.10.9.

## Give the outside team a clean environment

Freeze the staged editor, headless host and MCP adapter. Record their hashes.
Supply the SDK headers and libraries, supported toolchain, documented
service versions, domain contracts, sample inputs and an empty external
workspace. Deny access to private editor headers and generated internals.
Build each extension outside the checkout. Select trusted outputs at launch.

Installing or replacing a UI may change launch selection, user preferences
and layout. Fail if it changes the editor executable, the CLI, the adapter,
the domain implementation, the cook result for unchanged inputs or the
player. Give the second UI author only the public contracts. An internal
example that happens to live in a different folder is insufficient.

| Proposed launch | Human workflow | Commands and cook | Existing packaged player |
| --- | --- | --- | --- |
| Original view plus domain | Open, edit, preview, save | Available when granted | Runs independently |
| Different vendor's view, same domain | Open the same source, edit and undo | Same semantics and artifacts | Unchanged |
| Domain alone | No specialized view required | Headless validation, edits and cook remain available | Unchanged |
| UI present, required domain missing | Explain the missing provider, retain the tab and protect the file | Disable dependent actions and fail a requested rebuild explicitly | Prior good package still runs |
| Rendering service missing | Inspect and edit parameters, explain preview limitation | CPU validation and supported cook targets remain available | A player lacking a required runtime capability rejects that asset |

## 1. Material editor from another vendor

**Control.** The current [commands](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/AssetCommands.cpp#L249)
address a cooked mesh. The [graph evaluator](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/SurfaceGraph.cpp#L82)
folds up to 64 scalar or RGB nodes into parameters on the CPU. The
[recipe book](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/AssetRecipes.cpp#L380) lives
beside the scene. The [bake](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/AssetRecipes.cpp#L456)
produces a separate pack. [NGAP v1](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Assets/src/Format.hpp#L10)
embeds material data in a mesh. [Stock 3D](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Renderer.3D/src/ThreeD.cpp#L17)
selects a fragment program for a mesh set with a defined
[binding layout](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Renderer/include/NGIN/Renderer/Detail/Cooked.hpp#L14).
The graph currently cannot author arbitrary shader programs.

**First proof using existing semantics.**

1. Separate the recipe codec, typed evaluation, validation and cook from
   controller UI. Keep old sidecars and command IDs readable. Expose a
   public domain adapter. Preserve independent scene and recipe history.
2. Open one recipe in a graph workspace and in a third-party compact
   inspector. The graph view owns its pin rendering, pan, selection and
   preview sphere. The compact view owns a slider and inherited-value reset.
   Query `material.inspect` with a known fixture mesh ID. Choose a mesh
   with no graph connection overriding roughness.
3. In both views and via a granted client, invoke `material.set` with
   an argument object like the following, substituting the fixture ID.
   Start each run from the same clean input.

```json
{"mesh":"42","values":{"roughness":0.35}}
```

4. Verify one undo entry, both views updated, scene history untouched,
   unchanged graph layout in the other view and equivalent saved and baked
   bytes. Test `material.graph` separately with a typed link, a cycle and
   a missing node. Reject invalid graphs before commit. Remove the graph
   UI, reopen the saved data in the second UI and rebuild headlessly.

**Further capability requiring its own review.** Reusable standalone
materials need durable IDs, per-slot references and overrides, dependency
tracking and source migration. A shader graph needs a typed intermediate
representation, target-specific compilation, resource layout validation,
variant limits and matching runtime bindings. Reuse
[shader bundle metadata](../../../Packages/NGIN.ShaderCompiler/include/NGIN/ShaderCompiler/Bundle.hpp)
and the [last accepted preview pattern](../../../Tools/NGIN.Editor/src/LiveLighting.hpp).
Test a changed include, a binding mismatch and a missing target. Preserve
the last good preview with a stale marker. Reject unsupported exports.
A new rendering feature requires support from the selected runtime.
An editor swap alone should never require a new shader or runtime.

## 2. A new particle editor with its own timeline

**Control.** [Engine particles](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Engine/include/NGIN/Engine/Engine.hpp#L58)
have a capacity of 256 with 112 fireflies and room for 144 sparks.
[Simulation](../../../Packages/NGIN.Engine/src/Particles.cpp) is specific
to those effects. [World](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.World/src/World.cpp#L242)
extracts mesh poses and tint. The [scene reader](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Scene/src/Document.cpp#L402)
accepts v1 and v2, rejects required extensions and ties v2 to a directed
world. Optional [annotations](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Scene/include/NGIN/Scene/Document.hpp#L13)
can preserve metadata. Hiding required playback data in those annotations
would let an old reader silently omit an effect.

**Independent example for M9.10.9.** Start with a small, separately owned
effect document, a single seeded emitter, an ordered spawn/update/render
stack and a bounded CPU simulator. Keep it standalone. Supply a headless
cook tool and a tiny consumer with its own explicitly selected runtime
library. Use declared staged artifacts. This tests a genuinely new asset
without changing NGAP or the scene schema. The player can be a new example
built once, then frozen before swapping UI extensions.

- A vendor supplies **New Effect**, browser double-click, a central timeline,
  a detachable curve inspector, viewport spawn handle and transport
  controls. Opening the example leaves unrelated workspaces uncluttered.
  Another vendor supplies a stack and numeric fields using the same domain.
- A rate drag and a remote request both ask for a draft. The following
  illustrates the [existing envelope shape](../../guides/ngin-editor-automation.md#guard-a-change)
  with a proposed command and example document state.

```json
{
  "command": "studio.effect.rate.preview",
  "document": "effect-session-7",
  "revision": "12",
  "requestId": "rate-1",
  "arguments": {"emitter": "9", "particlesPerSecond": 48}
}
```

- Return a structured diff, lease and current revision. A second writer
  with the old revision must fail without changing the draft. Accept once,
  undo from the other view, redo, save, reopen and compare the emitted
  program against a clean headless cook. Disconnect while previewing and
  verify no write or history entry. Verify an expired command grant.
- Pin seed, step, bounds, maximum particle count and overflow behavior.
  Scrub by replaying from reset or a validated checkpoint. Compare counts
  and a state digest at ticks 0, 60 and 240 in the editor, headless runner
  and packaged sample on a pinned build. Verify rewinding after an edit
  drops invalid checkpoints. [World](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.World/include/NGIN/World/World.hpp#L31)
  uses 60 Hz and [Engine Runtime](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Engine/include/NGIN/Engine/Runtime.hpp#L42)
  uses 120 Hz. Start the example at 60 Hz. For a World integration use
  its tick and a declared integer substep count.
- Test an optional sprite preview with declared blend, depth and ordering.
  [Sorted transparency](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Renderer.Lighting/include/NGIN/Renderer/Transparency.hpp#L9)
  and its [After Hours use](https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Examples/Engine.AfterHours/src/Renderer.cpp#L641)
  offer a control for separable layers. Intersecting smoke, GPU simulation
  and full production effects need separate quality and cost studies.

**A plugin can itself be extended.** As a stress case, let the domain
publish a versioned operator registration service. A third vendor adds a
curve modifier with typed pins, units, validation and a lowering step into
already supported operations. The generic UI can present it through
descriptors. A custom widget is optional. Pin its semantic version in
dependencies. Remove it and retain the unknown node and connections
without silently cooking a different effect. An operation that cannot be
lowered needs an explicitly compatible runtime provider. The editor shell
should never learn a new opcode.

## 3. Remove Landscape and install another terrain tool

Use [Rowan Mere](../../guides/ngin-editor-world.md#automate-the-same-changes)
and its protected bend. Preserve the existing world model, commands,
project renderer, cooker and player. Remove the landscape **UI package**
entirely, restart and verify the host still opens scenes. A restored
Landscape tab explains what is missing. The camera, hierarchy and generic
inspector remain functional. The headless world commands still work.

Install an external spline tool that knows only the published domain
commands, coordinate conventions, picks and overlay services. Open the
same scene. Move anchor 3 of route 120 from (0, −9) to (0, 0) in the viewport.
Check that the protected maple blocks the change. Cancel, try (0, 9) and
compare the valid diff with `scene.landscape.preview` from a clean copy.
Apply once, undo in the scene, redo, save and reopen. Replay
the same input without a window. Verify the protected tree, unchanged
distant pages, focus after detaching a tab and recovery on device loss.

Finally test a vendor with a completely different terrain representation.
It may provide a separate document, preview adapter, cooker and player
library through the same host contracts. Never force it to impersonate
`Scene::Landscape`. Embedding a required new reference into existing scene
files would need a versioned scene and runtime proposal of its own.

**Stop condition.** A new panel enum, tool-specific pointer branch, hardcoded
command family in Python, private controller include, data loss on removal
or editor dependency in the player fails the corresponding proof.

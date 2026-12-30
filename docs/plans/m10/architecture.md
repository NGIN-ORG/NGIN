# M10.0 · Who owns an effect?

**Proposal for review.** Start by handing the same effect to two editor
vendors and an agent. Then take away the editor, the GPU and finally all
effects. The game must keep producing the same authoritative events.

The [source and replay audit](evidence.md) distinguishes current capabilities
from the following design. See [API sketches](interfaces.md) for what a
tool, compiler or player would exchange.

## From a gesture to a player

```mermaid
flowchart LR
    subgraph Tools
        A[Timeline view] --> H[Host commands and transactions]
        B[Independent inspector] --> H
        C[Granted MCP client] --> H
        H --> D[Versioned document codec]
        D --> S[Effect source and dependencies]
        S --> K[Offline compiler]
        H -->|Draft revision| K
        K -->|Diagnostics with source IDs| H
    end
    K --> P[Immutable program and output variants]
    P --> V[Isolated preview instance]
    P --> X[Staged player instance]
    W[Game tick events and fields] --> X
    X --> F[Read-only frame]
    F --> R2[Optional 2D output]
    F --> R3[Optional 3D output]
```

The stock timeline and a replacement inspector are ordinary consumers.
Each submits the same commands to a single owner of the source. Preview
and player run separate instances of the same cooked program. The game
never reads back a spark to decide if a target was hit.

| Responsibility | Proposed owner and dependency rule |
| --- | --- |
| Identity, focus, history, file safety, recovery, command grants, jobs and display surfaces | Extend the generic editor host and matching SDK. Add no particle-specific menus, codecs or callbacks to the shell. Validate changes with a non-effects tool too. |
| Source validation, edit semantics, module catalogue and diagnostics | An independent domain provider. Separate it from the choice of timeline or inspector. Use the same validators in offline cooking. |
| Dependency resolution and compilation | A host-side cooker that emits immutable runtime inputs. No authoring code, C++ compiler, DCC reader, UI graph or editor services in a player. |
| Program validation, fixed-tick execution and event limits | An optional CPU-capable effects library with no editor, World, ECS, renderer or window dependency. Keep the v1 sample runnable unchanged. |
| Event extraction, bindings, transforms and world streaming | The application or an optional World adapter. Consume committed state, convert units once and copy the events needed by the effect. No write-back into gameplay. |
| Acceleration | Optional compute provider with its own buffers and kernels. A GPU simulation may have several output consumers. A CPU simulation can draw without a compute provider. |
| Visibility, material binding, transparency, lighting and composition | Separate 2D and 3D consumers selected by the application. RenderGraph schedules declared accesses. Graphics owns portable device capabilities. Each view retains its own display transform. |

These are responsibilities, with package names left open. Keep the
[tooling and runtime separation decision](../../architecture/decisions/0002-tooling-runtime-separation.md).
Use one authored `.nginproj` per physical executable or library. The
Composition Graph drives build and staging. A game selects providers in
C++. A module in an effect means an operation in a program. It creates
no project product, manifest grammar or service locator.

### The first host change

Today [one extension document](../../guides/ngin-editor-extensions.md#share-a-document)
can be shared by multiple views. Two simultaneous effects need explicit
addressing. Reuse the current single-document path until a second document
is present. Route a request by session, document token and open generation,
then check its revision and the caller's grant. Never infer the write target
from the focused tab. Refuse ambiguous legacy requests.

Give each open source one canonical identity, baseline, dirty flag, preview
owner, undo history, recovery record and pending jobs. Opening a second
view onto the same file attaches to that state. A draft held by one client
blocks competing writes only on that document. Losing a lease cancels the
draft. Save, recovery and discard remain explicit. Closing the file retires
the token and any outstanding results, even if the same path reopens.
Allow one-document transactions initially. An operation affecting a scene
and a separate file must show two edits until atomic cross-file changes
have a defined rollback policy.

Keep today's 128 KiB source cap and 64 history entries as initial limits.
A full history can already cost about 8 MiB of raw snapshots per file.
Measure allocation overhead and set an aggregate host budget before raising
either. Use independently referenced modules for reuse. Never split one
change across files just to evade validation. A missing codec prevents
editing. A missing view can be replaced while the codec remains available.

Keep explicit native trust, matching SDK and restart rules. A host service
can request a preview using an opaque program handle, view size, camera,
tick and generation. It returns a host-owned image handle and completion
status. The host validates ownership, limits size and work, and retires
old images after readers and GPU fences complete. Keep the bounded RGBA8
canvas for CPU previews. No graphics device, command recorder or window
pointer crosses the public editor ABI. Trusted DLLs still share the process.

## Simulation and replay

1. **One clock.** Advance on completed World ticks at 60 Hz. A standalone
   application supplies its own monotonically numbered ticks at the
   program rate. The 120 Hz Engine callback and presentation rate cannot
   independently emit particles. Drain in tick order with a bounded work
   allowance. Track backlog. Exact replay consumes every tick. If a
   cosmetic profile allows a reset after a hitch, report the skipped range
   and invalidate histories. Never advance or delay the World to catch up.
2. **One input record.** Copy each event's tick, producer identity and
   generation, sequence, transform and payload. Sort by this key, reject
   duplicate keys and map events to stable emitter IDs. Sample continuous
   parameters at the tick boundary. Tag terrain and wind snapshots with
   their revision. A late field update applies on a later tick.
3. **One execution order.** Drain prior child events, update existing
   particles, record bounded contacts and retire expired particles.
   Accumulate rate as integer credits, evaluate authored bursts and accept
   requests in declared priority and stable key order. Initialize new
   particles at age zero. They first integrate on the next tick. Child
   events are visible at the earliest on the next tick. Reject immediate
   feedback, cyclic child references and unbounded fans at cook time.
   Cap the queue and work again at runtime. Count every rejection by cause.
4. **Reproducible variation.** For a new program version, use a specified
   counter-based random function keyed by instance seed, stable emitter,
   requested ordinal and channel. Consume ordinals before admission. A
   burst lost to overflow cannot reshuffle later random channels.
   A changed rate can still shift ordinals. Key independent event bursts
   by the originating event and local ordinal so a density edit does not
   change a later footstep. Keep Embers v1's original order and generator.
5. **Explicit spaces.** Author metres, seconds, radians and linear colour.
   Mark each binding as local or world space. A local plume follows its
   parent. World-space sparks keep their departure velocity. Record
   previous and current origins across rebases. On detachment choose
   drain, stop or restart explicitly. Never bind to a reused ECS handle.
6. **Small replay state.** Save the program and simulation fingerprints,
   tick, spawn credit, ordinal ranges, live records, pending events, parent
   transforms and input cursors. Include field versions or their recorded
   samples. Seek from the newest compatible checkpoint at or before the
   target and replay forward. Without matching inputs, explain why an
   exact seek is unavailable. Bound checkpoints by bytes and evict oldest
   first. Keep GPU history separate from authoritative saves.

A collision provider must declare its sampling space and tick. A swept
plane or sampled terrain can support repeatable dust and spray. Screen
depth misses occluded and off-screen surfaces. Use it only for explicitly
view-dependent detail, never for a shared event or a child expected to
survive a camera cut. Start with a swept segment for sparks. Compare capped
substeps for curved paths only after measuring misses.

### Live editing

| Change | Proposed effect on playback |
| --- | --- |
| Exposure, overlay, viewport, non-simulated output colour or gain | Rebind output data. Keep simulation and invalidate incompatible presentation history. |
| A burst at tick 120 | Keep compatible checkpoints strictly before tick 120 when dependency analysis proves earlier inputs unchanged. Recompute affected emitters and descendants. |
| Seed, force, lifetime, capacity, solver or event graph | Reset affected simulation from its earliest changed tick. If uncertain, rebuild the complete instance. |
| Invalid link, missing resource or failed compilation | Retain the last valid preview with an explicit stale revision and the offending input. Block publishing the invalid program. Never replace a good cook with partial output. |

Cancel superseded work. Publish only a result matching document generation,
draft or committed revision, dependency fingerprint and target profile.
Swap immutable programs at a tick boundary. Old frames keep a reference
through their last submission. A preview has its own clock and event tape.
Undo can reuse a cached artifact by content identity after validating inputs.

## One simulation, several views

```mermaid
flowchart TD
    T[Fixed ticks and input tape] --> CPU[CPU reference or analytic evaluator]
    T --> GPU[GPU update and survival flags]
    GPU --> SCAN[Stable scan and compaction]
    SCAN --> NEW[Admit requests and initialize]
    CPU -->|Snapshot or upload| F[Published frame]
    NEW -->|Barrier| F
    F --> A[View A visibility and draw lists]
    F --> B[View B visibility and draw lists]
    A --> S[Opaque tests and transparency ordering]
    D[View A depth and lighting inputs] --> S
    S --> O[View A HDR composition]
    O --> P[View A resolve and display]
    B --> Q[Independent view B output]
```

Only one simulation route feeds a given emitter for a tick. The second view
repeats visibility and composition. It must not integrate a second time.

- **CPU first.** Dense arrays by attribute, stable compaction and fixed
  pools. Evaluate simple constant-acceleration effects directly from birth
  time when the compiler proves the absence of stateful forces, events
  and collision. Compare cost against stored state at equal visible counts.
- **Compute trial.** Use a single queue initially. Mark survivors, prefix
  sum flags in stable order, scatter survivors and reserve the remaining
  contiguous range for requests. Precompute group counts and clamp dispatch,
  spawn, event and draw counts before writes. Count overflows independently.
  Stable rank determines survivors under pressure. An unordered atomic
  append can make winners depend on scheduling. Keep counters on device,
  copy a small delayed diagnostic sample and label its originating frame.
- **Hazards.** Declare compute writes before shader, index or indirect
  reads. Use distinct source and destination ranges or buffers. Recycle a
  frame slot only after all consuming views signal completion. Use a second
  queue only after proving correct fences, alias handling and a shorter
  measured critical path. Device loss cancels work and invalidates every
  resident handle. Recover from a compatible checkpoint or restart a
  cosmetic emitter with a visible diagnostic.
- **Culling.** Begin with conservative bounds expanded by output width,
  travel over lifetime, source motion and wind limits. Test against the
  union of active views. Cull draws per view. Simulation continues in the
  baseline. Analytic emitters can reconstruct at re-entry. Stateful effects
  need an explicit policy and hysteresis before sleeping. Keep selection
  stable by birth ID when reducing density. Fade existing particles and
  thin future births. Avoid hard camera-distance cuts.
- **Fallback.** A cook lists supported providers and required features.
  Select a tested CPU variant when compute is unavailable. Missing optional
  wind can use a declared constant. A missing required collision field or
  output fails that variant with a diagnostic. Never silently substitute
  screen depth for world collision. An effects-free player consumes no
  program and schedules no effects passes.

## The transparency decision

First integrate sorted premultiplied sprites in linear HDR, with stable
ties and depth testing against opaque geometry. Use explicit depth
conventions, convert to linear distance for soft intersections and sample
a separate readable depth copy if combined attachment and sample access
cannot be represented safely. Respect reversed depth where selected.
The current [D3D12 blend setup](../../../Packages/NGIN.Graphics.Backend.D3D12/src/Pipeline.cpp#L307)
and [Vulkan setup](../../../Packages/NGIN.Graphics.Backend.Vulkan/src/Pipeline.cpp#L195)
cover a limited set of operations. Test emission with zero extinction
and preserve destination alpha. Leave weighted blending behind a separate
graphics capability review.

A pane in After Hours exposes the central error. With one non-refracting
pane, partition plume fragments using the pane's depth **and coverage**
at each sample. Composite the far part, apply the pane once, then draw
the near part. Outside the pane, draw each fragment once. A single centre
sort key cannot give both answers. Use an offline sorted fragment reference
for multiple overlapping panes. Flag unsupported intersections explicitly.
Reject a technique that only passes from one side.

Start with thin, fast emissive particles drawn after the opaque temporal
resolve into HDR and before bloom, exposure and display mapping, where the
pipeline permits it. Compare against pre-resolve motion using birth IDs,
previous position, view transforms and valid coverage. Reject history on
birth, disocclusion, cut, teleport, seek and program replacement. A post-
resolve layer needs its own edge treatment and matching depth alignment.
Inspect both routes for shimmer and trails. Keep the selected route per
pipeline and measure the complete stack.

Use the [transparency and volume comparisons](research.md#transparency-and-motion)
before adopting mixed-resolution smoke, weighted layers, sparse sequences
or a live solver. A fire flipbook, a density injection and a simulated
fluid have different inputs and costs. Preserve a documented fallback
for every promoted output.

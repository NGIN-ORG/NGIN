# NGIN editor commands and authoring

Design notes for the [engine roadmap](ngin-engine-forest.md). Proposed operations
below illustrate behavior. See the [M5.1 review](measurements/m51-review.md)
for tested coverage and gaps. The [editor automation guide](../guides/ngin-editor-automation.md),
[scene session](../guides/ngin-editor-commands.md) and [CLI editor protocol](../reference/editor-protocol.md)
describe what works today.

The [M9.10.0 extension proposal](m910/README.md) applies these goals to
independently built workspaces. Its [replacement tests](m910/third-party.md)
separate the editor a user chooses from the provider that understands the
file and the runtime that consumes it.

## One operation for every editor action

A user should be able to ask an agent to move a tree, see the preview in the
open editor, approve it, undo it with Ctrl+Z and continue by hand. The agent
should be able to find the tree and check its result without reading pixels.
A plugin adding an erosion brush should get the same behavior.

Keep these responsibilities separate as new tools join the registry.

| Current owner | Keep here | Design criteria |
| --- | --- | --- |
| [Session](../../Packages/NGIN.Editor/include/NGIN/Editor/Session.hpp) | Windowless editing, validation, history, save and recovery | Wrap existing operations in typed handlers. Introduce a revision check for the entire editable state. A hierarchy revision alone misses transforms. |
| [Native controller](../../Tools/NGIN.Editor/src/Controller.hpp) | Input routing, hit tests, presentation and focus | List every action, shortcut, gesture, context menu and direct mutation. Bind each to a registered operation. Keep transient pointer samples local to the gesture. |
| [Workspace](../../Tools/NGIN.Editor/src/Workspace.hpp) and [project jobs](../../Tools/NGIN.Editor/src/ProjectJobs.hpp) | Windows, panels, viewport hosts and supervised processes | Register host operations for docking, camera, preview, diagnostics, play and jobs. Advertise which hosts are available. |
| [CLI](../reference/editor-protocol.md#authoring-plan) | Composition Graph, templates, snapshots, plans, build, launch and staging | Adapt the existing versioned responses. Validate manifest preconditions immediately before applying an approved workspace edit. Keep generated projects read-only. |

Every deliberate interaction has a semantic operation, including navigating
views, setting filters, moving a panel, changing focus, confirming a dialog
and cancelling a tool. A gizmo drag maps to begin, preview, commit or cancel.
Raw mouse motion, hover animation, repaint and OS events are implementation
details. Selection and layout belong to the editing session. Neither should
dirty the scene. The palette and menus show the same availability, shortcuts
and disabled reasons. Filter by context so adding a command adds no permanent
panel clutter. Preserve the [native workspace design](../guides/ngin-editor-design.md).

### Discovery and execution

1. **Register.** A feature supplies a namespaced stable ID and version, owner,
   label, typed arguments and result, units, bounds, defaults, required context
   and permissions, side effects, undo and retry behavior, diagnostics and
   examples. Queries are read-only operations. Reject collisions and unsupported
   versions. Generate client descriptions from these definitions.
2. **Inspect.** List and filter commands, explain availability, page through
   the scene tree and asset uses, inspect a property and its legal range,
   find the active selection, revision, dirty state, camera, play tick and jobs.
   Permit a bounded thumbnail, frame or diff on request. Address documents,
   objects, panels, views and assets by identity. Names can be ambiguous.
3. **Target.** Resolve selection into explicit targets once. Pass a document
   instance token, expected revision and request ID on a write. Carry 64-bit
   object and asset IDs as decimal strings across clients with limited integer
   precision. Preserve the existing [scene format](../guides/ngin-scene.md).
   Reopening a document invalidates old instance tokens.
4. **Preview.** Report the affected IDs, exact before/after fields, dependency
   impact, external effects and warnings. For a batch, validate against a
   staged state in order, then either publish one undoable edit or change
   nothing. Reject mixed batches containing external effects. A preview has an
   owner and an expiry. Other writers get a conflict during an active gesture.
5. **Commit.** Serialize writes on the owning thread. Recheck permissions,
   versions, source preconditions and targets immediately before publication.
   Increase a monotonic revision on every committed change, undo and redo,
   even when the document returns to an old saved state. Keep the existing
   dirty-state comparison. Return the new revision, changed IDs, warnings and
   an undo token where applicable. A stale write returns a conflict and fresh
   context. Never implicitly reload a dirty file.
6. **Recover.** Record who requested the operation, version, revision,
   normalized inputs, result and duration in a bounded journal. Redact secrets
   and machine paths. Deduplicate committed requests within a documented
   session window. Reject reuse with different inputs. Resolve a lost response
   by querying status. After expiry or restart, check actual state before any
   retry. Journal replay uses pinned inputs in a scratch project and skips
   external effects unless explicitly authorized.

Save, discard, reimport, build, launch, package and plugin loading each need
their own side-effect policy. Undoing a scene change cannot retract a published
file. Jobs return an ID, progress, diagnostics, output references and a terminal
state. Cancellation must distinguish a clean stop, partial output and an already
completed job. Keep existing good assets live after a failed rebuild.

### Optional MCP plugin

The editor owns the command registry. A local Model Context Protocol (MCP)
adapter translates the selected subset into discoverable tools and readable
resources. Keep the registry usable from C++, headless tests and other clients
without MCP or an AI model. No editor protocol dependency enters a player.

- Start with a client-launched [stdio transport](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports).
  Support an explicitly paired live editor, or an isolated headless session
  with its own workspace lock. A second process may read a snapshot. It must
  never silently become a competing writer for an open document.
- Pin and test a supported protocol revision. Use [tool discovery and invocation](https://modelcontextprotocol.io/specification/2026-07-28/server/tools)
  with input validation and structured results. Provide search and on-demand
  descriptions for large catalogs. Expose bounded [resources](https://modelcontextprotocol.io/specification/2026-07-28/server/resources)
  for scene summaries, diffs, previews and diagnostics. Offer equivalent
  read tools for clients that only support tools. Invalidate discovery when
  extensions change. Report an unavailable viewport in a windowless session.
- Map [request cancellation](https://modelcontextprotocol.io/specification/2026-07-28/basic/patterns/cancellation)
  to outstanding work. Disconnect cancels an uncommitted gesture. It does
  not roll back an acknowledged edit or guarantee a launched job stopped.
  Return job status on reconnect.
- Begin read-only with explicit workspace and action grants. Separate editing,
  writing files, destructive operations, execution and loading extensions.
  Bind approvals to the proposed changes, revision, targets and identity.
  Keep review and revoke controls outside agent authority. Treat descriptions,
  annotations, project text, logs and asset metadata as untrusted input.
  Never expose a general shell, arbitrary file API or raw memory access.
  Check canonical paths, including junctions and symlinks, against allowed
  roots. Limit batch sizes, payloads, job concurrency and execution times.
- Prefer feature registration at composition time. An optional provider
  registers commands, inspectors, importers or graph nodes through scoped
  handles. On unload block new work, drain callbacks, retire previews, release
  registrations and invalidate stale sessions. Verify history can still restore
  plain data or explicitly block unload. The existing [preview ABI](../../Packages/NGIN.Editor/include/NGIN/Editor/Preview.hpp)
  is private to one build. Keep it separate from the external command contract.

### Acceptance fixture

Use a disposable copy of [Grove](../../Examples/Engine.Scene/content/grove.scene.json).
Run the same sequence via native input, headless commands and two independent
MCP clients. Discover an object by mesh, inspect parent space, move it one metre
along local X, preview tint, group the edits, undo, redo, save, reopen, play
one tick, stop and inspect the result. Compare canonical saved bytes, IDs,
history transitions, dirty state, diagnostics and the extracted world. Verify
a human can undo the agent's change in the live window. Exercise camera,
dock, restore layout, capture and job cancellation on a capable host.

Fail the coverage test for an unregistered action or a new direct UI write.
Inject a stale agent write during a drag, duplicate request, invalid final
batch member, ID above 2⁵³, external disk edit, hostile asset name, path escape,
denied launch, plugin reload and dropped connection. Require unchanged state
and history after rejection. A sample extension must appear in both palette
and MCP without modifying either adapter.

## Material and mesh editors

Use the same document, inspector, preview, timeline, selection, cook, diagnostics
and history conventions across asset types. Every graph operation, including
wiring, searching, inspecting intermediate values and changing a parameter,
must work through commands. Keep graph layout and editor thumbnails out of
runtime assets. Share the editing infrastructure while allowing each domain
to validate and compile its own data.

### Material workflow

Start with the existing [standard, foliage and unlit materials](../guides/ngin-assets.md#author-a-material).
Edit typed parameters, texture assignments, UV scale, normal strength, coverage,
transmission and overrides under a neutral light rig and in the active scene.
Mark inherited and changed values with reset, source and usage navigation.
[Unreal material instances](https://dev.epicgames.com/documentation/unreal-engine/instanced-materials-in-unreal-engine)
illustrate why frequent parameter changes deserve a short path.

Add reusable typed subgraphs for layers, bark, moss, rock, wetness and leaf
variation once presets show the missing controls. Separate runtime values
from compile-time switches. Show affected passes, variant count, texture
memory, overdraw and compile diagnostics at the offending node. Apply opacity
and deformation consistently to color, depth, picking, shadows, motion and
any traced representation. Compile asynchronously, reject incompatible pins
and cycles, cap variants and keep the last valid preview. Prove a one-value
edit avoids shader compilation, and that a failed graph cannot corrupt a cook.

### Mesh and collision workflow

Inspect import scale, axes, pivots, bounds, normals, tangents, UVs, winding,
material slots, sockets, submeshes, LODs, meshlets, wind weights and streaming
cost. Edit pivot, section mapping, simplification limits and collision as
non-destructive recipes. Preserve stable subpart IDs and explicit overrides
through reimport. Show conflicts when an upstream part disappears. Keep the
original and a reversible diff.

| Author choice | First use | Required feedback |
| --- | --- | --- |
| Auto-fit box, sphere or capsule | Crate, rock, trunk | Extents, transform, fit error, layer and query filter |
| Convex hull or compound convex decomposition | Moving prop or branching object | Hull count, vertex budget, lost openings, contact cost and fallback |
| Concave triangle mesh or terrain heightfield | Static cliff, cave, bridge or precise query | Winding, holes, seams, memory, cook time and supported body types |
| Custom proxy | Artist mesh, hand-built primitive compound, trigger or disabled parts | Source, locked shapes, collision channels and reimport conflicts |

Compare [simple and complex collision](https://dev.epicgames.com/documentation/en-us/unreal-engine/simple-versus-complex-collision-in-unreal-engine)
and [collision-aware decomposition](https://colin97.github.io/CoACD/).
Automatically suggest shapes on import. Expose quality and cost before accepting.
Default moving concave objects to compounds and reject unsupported dynamic
triangle meshes with a diagnostic. Pin cook inputs and provider versions.
Keep simulation shapes independent of camera LOD, wind and render residency.

Overlay collision and trace rays, capsule sweeps and contacts in edit and play.
Test a hollow stone arch with a traversable opening, a moving log, a thin
railing, mirrored scale and a malformed mesh. A reimport must preserve a custom
opening. A headless replay and the player must agree on passage and contacts.

## Directed procedural worlds

The [M9.0 design review](m90/README.md) turns these goals into a proposed
[evaluation model](m90/architecture.md) and [editor workflow](m90/editor.md).
The [implementation audit](m90/current-world.md) distinguishes an oak
mesh hierarchy from a planted tree and a generated site. The proposed
operations below are future work.

The daily workflow should start with a sketch. Draw a road between two anchors,
paint a dry meadow on one side, protect the skyline, pin a single oak and ask
why a fern appeared on the verge. Offer preset controls and immediate local
previews first. Let artists open the graph behind each preset and replace
individual rules. Keep this authoring work after the first realistic scene.

- **Inputs.** Separate immutable terrain and drainage, authored splines and
  zones, biome rules, generated candidates, manual overrides and gameplay
  deltas. Expose seed, spacing, species, age, aspect, slope, elevation, moisture,
  sunlight, disturbance, edge falloff and succession. Show each mask and its
  contribution at a selected point. [Houdini's terrain masks](https://www.sidefx.com/docs/houdini/nodes/sop/heightfield_maskbyfeature.html)
  are a useful model for composable constraints.
- **Roads and rivers.** Edit centerline, grade, width, crossfall, shoulders,
  banks, drainage, junctions and exclusions. Allow a suggested route using
  [terrain-weighted path costs](https://onlinelibrary.wiley.com/doi/10.1111/j.1467-8659.2009.01612.x).
  Pin bends or reject a suggestion. Preview cut and fill, bridge or ford,
  decals, verge planting, collision and navigation together. Resolve drainage
  before final planting. Report impossible grades and conflicting crossings.
- **Composition.** Give protected areas and locked landmarks explicit priority.
  Resolve overlapping zones with visible order and blend weights. Scatter
  stands, gaps, margins and understory at different scales. Use age cohorts,
  competition, shelter and deadfall to create related groups. Preserve authored
  negative space. Save, exclude, move or promote individual instances and
  record why generation accepted or rejected them.
- **Locality.** Learn from [hierarchical PCG grids](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-pcg-generation-modes-in-unreal-engine)
  and [spline sampling](https://dev.epicgames.com/documentation/en-us/unreal-engine/procedural-content-generation-framework-node-reference-in-unreal-engine).
  Give each candidate a stable key derived from world, generator namespace,
  layer, home cell and candidate slot, independent of iteration order.
  Keep recipe revisions in cache keys. Read a neighbor margin, emit once
  from the owning cell and resolve ties deterministically. Track nonlocal
  dependencies such as a river catchment explicitly. Preview the affected
  cells and recook only their dependency closure.
- **Proof.** Reroute one bend across a four-cell corner. The pinned oak and
  distant cell hashes survive. Compare full and incremental cooks across
  worker counts, inspect the verge and drive over seams. Undo must restore the
  original output. A generator upgrade produces a migration diff for saved
  overrides and orphaned IDs. Bake final tiles for low-cost runtime use.

## Particle and effects editor

The [M10.0 design review](m10/README.md) connects these goals to a
[two-document interaction study](m10/editor.md), a proposed
[command and runtime interface](m10/interfaces.md) and a
[Windows replay control](m10/evidence.md). The [native M10.9 review](../journal/m10.md)
covers the [two tools and MCP commands](../guides/ngin-effects-studio.md)
and the [portable runtime](../guides/ngin-effects.md).

Study [Niagara's systems, emitters and timeline](https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-niagara-effects-for-unreal-engine).
Begin with drifting seeds, dust kicked up by a footstep and waterfall spray
turning to mist. Save reusable spawn, initialize, update, event and render
modules. Provide curves, typed parameters, subeffects, data interfaces,
sprite, ribbon, mesh and volume outputs, scrubbing, solo, bounds and a live
cost view. Expose wind, depth, lighting, terrain and collision through explicit
inputs. Validate missing inputs, cycles and unbounded event chains.

Keep gameplay events on fixed simulation ticks and cosmetic particles
replaceable. Start with a seeded CPU reference, then budget GPU simulation,
sorting, fill rate, volume injection and memory per effect and view. Test
culling, camera cuts, rewind, emitter reload, reduced quality and disabled
effects. Compare emission timing and distributions across providers. A
headless run must preserve gameplay with every visual emitter removed.

## Networking preparation

Keep three lifetimes separate. A document edit belongs to authoring history.
A player's ticked input belongs to simulation. A replication update belongs
to a connection and its authority model. An editor command must never become
a multiplayer RPC by default.

**Reserve now.** Use the [world's fixed tick](../../Packages/NGIN.World/include/NGIN/World/World.hpp),
explicit inputs, seeded random streams, ordered events and versioned save
state. Distinguish authored IDs, generated keys, transient ECS handles and
network IDs with spawn generations. Think through unload, destroy, reuse and
late join. Capture enough authoritative state for a restore and replay test.
The render snapshot contains transforms and presentation data. It cannot
restore a simulation. Keep interest independent of camera visibility and
gameplay collision independent of a client's detail level.

**Build with a game.** Start with a headless authoritative server and two
clients operating a gate in different streaming cells. Test an in-memory
transport with controlled delay, jitter, loss, reordering and duplication
before selecting a wire implementation. Evaluate [NGIN.Base networking](../../Dependencies/NGIN/NGIN.Base/docs/Network.md)
for transport. Keep message versioning, bounds, authority checks, input rate
limits, snapshots, deltas and resynchronization in an optional game layer.
Use [interest lists per connection](https://dev.epicgames.com/documentation/en-us/unreal-engine/replication-graph-in-unreal-engine)
and measure client [prediction and resimulation](https://docs.unity3d.com/Packages/com.unity.netcode@1.5/manual/prediction.html)
where latency warrants them.

Replicate the world recipe identity and authoritative changes to generated
objects. Verify a content match or require a compatible snapshot. A late
joiner must see the same gate, removed tree and collision state. Test an old
packet after ID reuse, disconnect, reconnect, malicious inputs, a content
mismatch and bounded catch-up. Publish bandwidth per client, server tick time,
correction size, memory and recovery time. Do not assume bitwise cross-machine
physics determinism or add a server dependency to offline play.

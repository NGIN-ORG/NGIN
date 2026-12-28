# NGIN engine, runtime, editor and forest demo

**Proposed implementation plan.** Build a small playable grove through the
production asset, world, rendering and editor paths. In the same milestone,
ship a 2D sample and run its simulation headlessly. Then grow the grove into
a dense, streamed forest and qualify it on physical GPUs. The engine is ready
for a second game when that game can replace the rendering pipeline, use its
own components and ship without the editor or unwanted features.

Start with [the first six changes](#first-six-changes). The
[milestones](#delivery-milestones) specify what can proceed in parallel and
what evidence closes each stage. Names, scene sizes, hardware budgets and
quality thresholds below are proposals. No performance result is implied.

## M5 Windows review candidate

The [release review](measurements/m5-review.md) covers the standalone
games, editable projects, native editor recovery, repeatable camera tour,
image comparison and qualification scripts. The Windows NVIDIA results
apply to this machine. Cross-vendor tests, physical display measurements
and visual sign-off are still required for the release gate.

## M4.6 Windows review

The [forest, renderer and editor review](measurements/m46-review.md)
includes the 176 m horizon, three streaming grids, world lighting,
screen-space reflections and the two cold crossing comparisons. It also
covers the material and texture contracts, the forward/deferred experiment,
live shaders, frame inspection and editor authoring changes. The test
scope is Windows with Vulkan and D3D12 on one RTX 4080. Physical display
and cross-vendor qualification, distribution and recovery remain open.

## M4.5 development checkpoint

The [forest and editor review](measurements/m45-review.md) records the
boundary checks, native preview workflow, GPU contracts, 1440p and 4K
measurements, and remaining work before release qualification.

## M4 development checkpoint

The [implementation and test record](measurements/m4-review.md) links to the
playable products, renderer measurements, G6 decisions and outstanding
qualification work. The original targets below remain the acceptance criteria.
The [native editor](../../Tools/NGIN.Editor/README.md) edits the Bell Crossing
camera path and landscape. The [mixed sample](../../Examples/Engine.Mixed/README.md)
uses assets from the [2D game](../../Examples/Engine.Woodland/README.md)
and the independent scene players.

## First playable prototype

[Briar](../../Examples/Engine.Forest/README.md) exercises two representations of
the same trail. [NGIN.Platform](../../Packages/NGIN.Platform/README.md) separates
native windows from replayable input. [NGIN.Engine](../../Packages/NGIN.Engine/README.md)
runs optional physics and particle plugins. The demo has procedural geometry,
GPU frustum culling, a fixed render pipeline and in-memory block editing.
The [WSL player](../../Examples/Engine.Forest/README.md#check-the-renderer-in-wsl)
also exercises a Linux OpenGL provider with the same HLSL sources.
The editor uses cooked landmark previews. The forest player builds its own
procedural geometry from ECS-extracted landmark poses. Full physical Linux
and multi-vendor hardware qualification remains open.

### Briar development baseline

The [Windows RTX 4080 baseline](measurements/briar-win-4080.md) covers
D3D12 and Vulkan from 720p through 4K. At 1440p the median of three short
trail runs was 794.0 presents/s on D3D12 and 971.4 on Vulkan. The
[machine-readable results](measurements/briar-win-4080.json) separate
the resolution sweep, still-air comparison and longer host traces.

The first WSLg check used an RTX 4080 through Mesa 25.2.8 D3D12, GCC 15.2
Release, 1280×720, a 2048² sun map, daylight, wind and HUD enabled. With
30 warmup frames and 120 measured intervals, hardware OpenGL delivered
225.5 presents/s with a 6.12 ms p95. Software Vulkan on llvmpipe delivered
9.8 presents/s with a 113.89 ms p95 on the same route. Three 600-interval
hardware runs measured 223.7–227.7 presents/s. These are host observations
on one development setup. Display refresh, GPU timestamps and the native
Windows and Linux qualification gates are separate measurements.

[Record a run](../../Examples/Engine.Forest/README.md#compare-frame-delivery)
with `--benchmark 600 --record trail.json`. For correctness, use `--verify`.
The accelerated opening view selected 1,909 of 2,811 clusters. Culled and
full geometry agreed in both worlds at 1280×720 within the RGB tolerance.
The voxel edit changed 102,807 pixels and undo restored the image.

Before integrating ECS, assign fixed-step ownership to one scheduler and test
the existing plugin ticks against the headless replay. Avoid advancing two
accumulators for the same world. Replace whole-world voxel uploads with dirty
chunk updates and test that switching content does not change rendering or
input contracts. Evaluate collision providers on a common fixture of spheres,
steps, slopes, thin walls and stacked bodies. Compare contact error, tunneling,
determinism, memory and CPU time against the prototype before adopting a solver.

The same WSL GPU passed the [Hello.Graphics visibility and transient checks](../../Examples/Hello.Graphics/README.md#linux-opengl-visibility-checks).
The six-pass fixture produced 25,008 visible IDs from 100,032 candidates,
with matching IDs, arguments and pixels. [Harbor](../../Examples/Graphics.Harbor/README.md#linux-opengl-checks)
reported 598 and 698 visible groups in the two verification views at
512×288 and replaced 24 textures including eight evictions. Its GLX
presentation check completed 15 frames. The 4,096-image material test,
Wayland and Settings overlay were exercised only on software Vulkan here.

## What we will deliver

| Product | What someone can do with it | Proof of separation |
| --- | --- | --- |
| Engine libraries | Select world, assets, input, rendering and game features independently. Supply a custom pipeline or game system in C++. | Build a renderer test from a synthetic scene without an ECS world. |
| Runtime | Load cooked content, step a world, accept input, stream resources and present a frame. Run the same systems without a window. | A staged player runs with the source tree, cooker, editor and shader compiler absent. A headless replay needs no graphics SDK. |
| Editor | Open a workspace, import assets, build scenes, inspect frames, play, undo, save and package. | A scene edited in one process opens in a clean player with the same IDs, camera and content revision. |
| `Examples/Engine.Forest` | Walk and fly through a forest, change the sun and wind, interact with vegetation and replay a fixed route. | The example owns game rules, environment art, biome data and camera paths. No engine library depends on it. |
| `Examples/Engine.2D` | Edit and play a scrolling tile world with animated sprites, collisions, layered transparency, UI and 2D lights. | Its build closure excludes terrain, meshlets, 3D lighting and the editor. A mixed scene can still draw sprites inside a 3D view. |

### The forest experience

Walk from a shaded trail past backlit ferns into a clearing. A gust moves
through the canopy before reaching the understory. Step through grass, circle
a fallen log and look up into overlapping leaves. Rise above the trees, turn
quickly and descend into a different cell. The same route must work under
direct input, in the editor and as a repeatable recording.

Build a **32 × 32 m** art reference first. Expand to **256 × 256 m** for
visibility and shading, then **1 km²** for streaming. Start the stress fixture
at 50,000 tree instances and 5 million understory clumps across the full map.
Count placed, resident, submitted and visible instances separately. Record
the number of blades per clump, masked screen coverage, triangles, meshlets
and shaded pixels. Freeze the fixture and its seed before comparing runs.
Keep the art-directed route and the synthetic worst case as separate tests.

## Starting point

| Use today | Work the engine needs |
| --- | --- |
| [Core](../../Packages/NGIN.Core/README.md) supplies application lifecycle, services, configuration and task lanes. [ECS Simulation](../../Dependencies/NGIN/NGIN.ECS/docs/Simulation.md) owns fixed and variable updates. | Coordinate input, simulation, asset publication, extraction, rendering and teardown. Give each world its own clocks and state. |
| [Hello.Graphics](../../Examples/Hello.Graphics/README.md) checks visible IDs, counted indexed indirect draws, texture arrays, transient reuse and presentation. [Harbor](../../Examples/Graphics.Harbor/README.md) combines cell culling, shadows, HDR and whole-image streaming. | Keep these independent regression fixtures. Move reusable behavior into tested libraries when the engine needs it. Establish physical GPU baselines before making throughput claims. |
| [Graphics](../guides/ngin-graphics.md) exposes per-mip and layer handles, compute sampling, GPU timestamps and counted indirect draws. [ShaderCompiler](../../Packages/NGIN.ShaderCompiler/README.md) also cooks mesh and task stages. | Broaden format and sampler support, storage images, multiple targets, graph buffer ranges and validation across more hardware. |
| [UI surfaces](../guides/ngin-ui-surfaces.md), the [graphics adapter](../../Packages/NGIN.UI.Renderer.Graphics/README.md) and [CLI editor protocol](../reference/editor-protocol.md) power the native editor. | The CLI owns project discovery and build semantics. Keep the editor's undoable document commands independent of display, authoring UI and ECS lifetimes. |

## Architecture and ownership

Treat these as proposed ownership boundaries. Introduce a package when its
first consumer and test land. Keep implementation details private until a
second use demonstrates the interface. Use static composition by default.
Reserve native plugin boundaries for features that need independent loading
and have tested lifetime and ABI rules.

| Owner | Owns | Dependency rule |
| --- | --- | --- |
| `NGIN.Base`, `NGIN.Log` | CPU data structures, allocation, math, time, execution, I/O, serialization and diagnostics | No world, asset policy, GPU or editor dependencies. |
| `NGIN.Platform`, `NGIN.Input` | Windows and Linux window events, displays, cursors, devices, action maps, recording and replay | Native handles stay in adapters. Replay and action evaluation work without a window. |
| `NGIN.Assets` and host cooker | Stable asset IDs, dependency manifests, cooked packs, versioned readers, requests and CPU residency | Keep importers, source decoders and build tools out of the player. GPU upload belongs to the renderer. |
| `NGIN.Scene` | Authored documents, stable object IDs, prefab references, overrides, validation and migrations | Plain data and asset references. A world adapter instantiates runtime components. |
| `NGIN.World` | ECS simulation, transform hierarchy, cell activation, gameplay schedules and world queries | No graphics or UI. Optional systems declare reads, writes and ordering. |
| `NGIN.Graphics`, native providers, `NGIN.RenderGraph`, `NGIN.ShaderCompiler` | Portable GPU contracts, native execution, pass scheduling and offline shader tooling | Keep scene, material policy, ECS, Core and UI outside these libraries. |
| `NGIN.Renderer`, `NGIN.Renderer.2D`, `NGIN.Renderer.3D` | View and pass contracts, GPU scene, histories, resource caches and independently selectable pipelines | Consume immutable render data. Each feature owns its passes and shader variants. |
| `NGIN.Engine` | Runtime composition with Core, world-to-render adapters, frame pacing, diagnostics and shutdown | The game selects features. A headless configuration links only the services it uses. |
| `NGIN.Editor` and game executables | Editor tools, document transactions and play sessions, or game-specific startup and rules | Both consume runtime libraries. Editor extensions and authoring metadata stay out of shipped games. |

Use [one physical product per project](../architecture/decisions/0003-one-product-per-project.md).
Expose reusable packages under `Packages/`. Register new host tools and the
editor under `Tools/` in [workspace discovery](../../NGIN.ngin) when added.
Use existing [generator actions](../guides/generators.md) and staging for
cooked outputs. Build selection belongs to the Composition Graph. C++ owns
[runtime composition](../architecture/decisions/0002-tooling-runtime-separation.md).
The render graph schedules a frame. None of these requires new manifest grammar.

### Improve the foundations with every feature

Prefer NGIN facilities over direct standard library use in new engine code,
including public APIs. Check the owning library first. If a facility is missing,
write the smallest failing consumer case, implement the reusable behavior in
its owner, test and benchmark it there, then adopt it in the engine. Document
remaining standard library use at compiler, native SDK and interoperability
boundaries or where no suitable facility exists. Avoid aliases that merely
rename standard types. Review remaining gaps at each milestone.

| First consumer | Reuse and extend where measurements or tests show a gap |
| --- | --- |
| Cameras and culling | Base Foundation vectors, transforms, geometry and SIMD. Test reversed infinite depth, optional far planes, negative scale, shear and camera-relative coordinates. Compare scalar, vectorized and shader results. |
| Frame extraction and cooking | Base `Vector`, `FlatHashMap`, `Expected`, text, hashing, linear and tracking allocators. Measure growth, alignment, failure behavior, peak scratch bytes and allocation counts. |
| Jobs and streaming | Base Execution, IORuntime, IO, VFS and Serialization. Add bounded range reads, cancellation or priority handling where needed. Account for ECS workers and Core lanes in one CPU budget. Test shutdown with outstanding I/O. |
| World and editor | Extend ECS change tracking, removal reporting or scheduling if extraction needs it. Extend Reflection and MetaGen for stable field IDs, ranges, units and migrations. Add missing docking, viewport, accessibility and virtualization support to UI. |
| Profiling | Correlate Base clocks and allocation counters, ECS traces, Log events, graph passes and GPU timestamps by frame and view. Keep capture bounded and measure its overhead. |

The [current Graphics contract](../guides/ngin-graphics.md) deliberately
supports standard-library-only consumers. Audit its public and internal types
in the first milestone. Trial Foundation-backed scratch storage and results
in a measured workload. Before changing the standalone dependency contract,
record the dependency, API migration, compile cost and runtime evidence in an
architecture decision. Update providers, graph, compiler integration, UI,
examples and installed-consumer tests together for any accepted change.

Follow [Base component ownership](../../Dependencies/NGIN/NGIN.Base/docs/Components.md)
and the [stabilization checks](ngin-base-stabilization.md). For Base, ECS,
Reflection and Log, land tested changes in their own repositories and then
update the workspace pins. Keep the consumer test with the pin update.

## First six changes

Each row is a reviewable unit or a small series if it crosses repositories.
Start **01, 02 and 03** in parallel. Hardware access can delay qualification
without blocking CPU tests, content work or editor development.

| ID | Owner and work | Depends on | Acceptance |
| --- | --- | --- | --- |
| 01 | Graphics. Reproduce Hello.Graphics and Harbor, inventory device features and add a machine-readable run record. Select and name reference machines. | Existing examples | Save adapter, driver, build, command, visible counts, captures and timing method. Track unavailable runs explicitly. Reproduce 25,008 of 100,032 visible candidates in the existing check. |
| 02 | Foundation. Specify metres, right-handed Y-up, local forward −Z, column-vector math, zero-to-one reversed depth and camera-relative rendering. Test CPU to HLSL matrix packing explicitly. | Existing Base math | Near depth maps to one, distant depth tends to zero and no invalid far plane rejects objects. Finite, infinite and orthographic tests include mirrored instances and a large origin shift. |
| 03 | Assets and Scene. Create a versioned document, deterministic cooker fixture and reader for a textured quad and a tree with stable IDs. Start the reference art and source provenance register. | Existing Base IO and Serialization | Moving a source preserves its ID. Clean and incremental cooks agree. Corrupt input, a dependency cycle and a missing asset give actionable errors. |
| 04 | World and Engine. Add a hosted, headless player with an input recording, transform propagation, fixed steps and owned extraction. | 02, 03 | Replay 600 ticks twice with matching state on the same build. Handle pause, single step, deletion, reparent rejection and two simultaneous worlds. Run without a graphics backend. |
| 05 | Platform and Renderer. Present the quad and tree from the same cooked pack in separate 2D and 3D configurations. Add a custom debug pass. | 02–04 and a working provider from 01 | Compare offscreen reference views. Resize, minimize and resume. Remove the 3D package and run the 2D player. Verify one present per window per frame. |
| 06 | Editor. Open the sample, select and move an object, undo, redo, save, reopen, play and stop. Stage a standalone player. | 03–05 | Editor and player agree on transforms and asset revisions. Play changes disappear on stop. A failed save leaves the previous document intact. |

**01 implementation.** [Windows native checks](measurements/briar-win-4080.md)
passed for the three staged applications and both providers on one machine.
Device inventory and host phase tracing are available. Next split frame-slot
waits from CPU recording and add GPU timestamps. Native Linux, additional
vendors, a constrained reference machine and the longer adoption gates
remain open. The portable Graphics surface retains its standard-library-only
dependency contract. A Foundation scratch-storage trial is still pending.

The [Briar woodland update](../../Examples/Engine.Forest/README.md#cost-of-the-woodland-detail)
adds wind weights, directional leaf clusters, procedural surfaces, local
amber lighting and filtered shafts. [Repeated 1440p runs](measurements/briar-woodland-win-4080.json)
measure the combined host cost on the same GPU. The example still generates
its own geometry. Replacing the demo render path with a production scene
requires a richer mesh and material contract than the first cooked fixtures.

**02 implementation.** [Engine coordinates](../guides/engine-coordinates.md)
defines the import, transform and projection conventions. Foundation provides
camera-relative affine transforms, mirrored and sheared bounds, reversed
projection and frustum extraction with an optional far plane. The
[camera fixture](../../Examples/Hello.Graphics/tests/Camera.cpp) compares
Foundation and HLSL clip coordinates on the GPU. Windows D3D12 and Vulkan
passed on the RTX 4080. WSLg OpenGL and software Vulkan also passed.
Native Linux hardware coverage remains open.

**03 implementation.** [NGIN.Assets](../guides/ngin-assets.md) provides
versioned source documents, original textured quad and tree fixtures,
a deterministic generator and an allocation-free pack reader. A Windows
CLI consumer staged and reopened the same 812 bytes as a clean cook.
GCC 15.2 under WSL and clang-cl on Windows produced identical pack bytes.
A texture edit reused two of four chunks and changed the dependent mesh
revision. Stage files currently require a fixed project-relative output
location. [NGIN.Scene](../guides/ngin-scene.md) now reads and writes
versioned hierarchies with stable object and mesh IDs and double-precision
affine transforms. Its checks cover a 50,000-object hierarchy, unknown
authoring data, invalid references and both cooked fixtures. The larger
art reference and output-independent staging remain open.

**04 implementation.** [NGIN.World](../guides/ngin-world.md) uses an
independent ECS simulation per world. The [Core replay](../../Examples/Engine.Replay/README.md)
compares 600 successive fixed ticks from two instances of the grove on
the same build without a graphics backend. Tests cover owned snapshots,
pause, single stepping with a backlog, subtree deletion and preserving
world transforms during reparenting. Extraction currently copies the full
mesh set. Measure larger scenes before adding incremental extraction.

**05 implementation.** The [two players](../../Examples/Engine.Scene/README.md)
select independent [renderer packages](../guides/ngin-renderer.md) and
stage identical packs. Both add a custom object origin pass. On Windows,
Vulkan and D3D12 passed full offscreen pixel references, pose and overlay
checks, native resize, suspension and restore with one present per frame.
A 2D-only build passed without a 3D dependency. WSL Vulkan passed with
software rendering. The first pipelines use point sampling and fixed
lighting for opaque meshes. The players exercise full snapshots and
per-frame uploads. No throughput target is claimed for this path.

**06 implementation.** The [native editor](../../Tools/NGIN.Editor/README.md)
opens the two sample projects through [CLI snapshots](../guides/ngin-editor-workspace.md).
The [session library](../guides/ngin-editor-commands.md) owns selection,
transform transactions, history and guarded saves independently of the
runtime. A separate ECS world runs the current edits during play. The staged
players agreed with the editor on world poses and cooked asset revisions.
Neither player resolves the editor or UI. Windows Vulkan and D3D12 and WSL
software Vulkan restored the original editor image after cancel and Stop.

On the RTX 4080, the Release build measured p95 from inspector update to
offscreen GPU completion over 60 samples per view after five warmups at
1408 × 832. The three-tree grove took 5.17 ms on Vulkan and 6.37 ms on
D3D12. The quad took 6.24 ms and 4.00 ms respectively. These measurements
exclude input dispatch, presentation and readback. The reference grove
latency gate remains open. M1 still needs generic reflected properties,
the 32 m scene and the playable sprite room. This inspector edits local
transforms and displays cooked asset metadata.

For 01 follow the existing [native checks](../../Examples/Hello.Graphics/README.md#run-the-native-test-suite)
and [Harbor verification](../../Examples/Graphics.Harbor/README.md#capture-and-test).
Run D3D12 and Vulkan on the same Windows GPU and Vulkan on native Linux.
Keep software runs in a separate correctness report. Reuse the
[graphics adoption gates](ngin-graphics-proposal.md#what-must-pass-before-adoption)
for queue, memory, presentation and device-loss testing.

## Delivery milestones

| Stage | Entry | Deliverable and release gate |
| --- | --- | --- |
| M0 · Baseline | Current workspace | 01–03 complete. Record physical GPU results, chosen budgets and reference art. Resolve the Graphics dependency decision before changing its public surface. |
| M1 · Edit and play | 02–03 and one working provider | 04–06 plus the 32 m grove and a playable sprite room. Stage both from a clean checkout. Headless, 2D-only, custom-pass and editor isolation tests pass. |
| M2 · Programmable frame | M1 and native baseline | Complete G1–G2 below. Ship lit mesh and sprite pipelines, material instances, multiple views and frame inspection. Swap a pipeline without editing the runtime. |
| M3 · GPU visibility | M2 and indexed source meshes | Complete G3–G4 on the 256 m scene. Demonstrate GPU culling on indexed and native mesh paths, prove conservative visibility and publish cost by pass and device. |
| M4 · Forest fidelity and scale | M3, approved art set and streaming tests | Complete G5–G6. Walk the full map with wind, interaction, stable shadows, indirect light and bounded streaming. Review stills and moving sequences. Complete the independent 2D game and mixed view. |
| M5 · Demo release | M4 | Pass the performance, image, editor, packaging and recovery gates below on the declared matrix. Deliver a standalone build, editable project, benchmark route and reproduction notes. |
| M6 · Second production use | M5 | Build a different game or scene with its own pipeline and gameplay module. Remove forest assumptions, exercise migrations, document extension APIs and decide which contracts can stabilize. |

Begin art production, editor document tests and the 2D path during M0–M1.
Develop streaming against synthetic packs while GPU visibility work proceeds.
Start native mesh shader bring-up once G1 exposes capabilities. Compare it
against the same content only after G3. Keep the last passing player runnable
throughout. Split each stage into work items by the owners below and attach
test logs, captures and revision IDs when closing them.

## Runtime and content contracts

### A frame and its lifetime

1. The host drains window and device events, routes focused input to UI and
   timestamps game actions. Inject recorded actions at tick boundaries.
   Publish completed asset revisions at a defined boundary.
2. Drive one `Simulation` per world from Core. Start at 60 fixed ticks per
   second with bounded catch-up. Track backlog explicitly. Run gameplay,
   collision and animation in declared schedules. Apply structural commands
   before deriving world transforms. Reject cycles and singular inverse edits.
3. Extract after committed changes. Copy current and previous transforms,
   stable render IDs, bounds, lights, sprites and material references into
   owned buffers. Track additions, edits and removals. Periodically compare
   incremental output to a full rebuild. Never retain [ECS query memory](../../Dependencies/NGIN/NGIN.ECS/docs/ErrorsAndThreading.md).
4. The renderer consumes a versioned snapshot, interpolates from simulation
   poses and updates persistent GPU tables by dirty range. Keep motion history
   relative to the last rendered frame per view. Invalidate it on cuts, world
   changes, teleports and incompatible resolution changes. A stalled renderer
   must neither overwrite live data nor grow an unbounded snapshot queue.
5. Record the selected graph, composite UI and present. Recycle CPU scratch
   after its last CPU reader and GPU resources after all referencing queue
   points complete. Test a failed submission after earlier submissions succeed.
   On shutdown stop new requests, cancel jobs, drain valid work and release
   worlds, devices and services in dependency order. A lost device must unblock
   waiters and preserve diagnostics.

### Assets, scenes and streaming

- **Authoring.** Separate persistent object and asset IDs from ECS handles,
  file paths, content digests and descriptor indices. Give components and fields
  stable serialized identities. Preserve unknown authoring data on round trips
  and reject unsupported required versions during cook. Test prefab nesting,
  override conflicts, missing references and a migration from an older fixture.
- **Cooking.** Begin with small checked-in source fixtures. Add a mesh and
  material import path such as glTF plus texture, terrain, animation and sprite
  sources. Normalize units, axes, winding, tangents and color spaces. Record
  provenance and distribution rights. Evaluate importer and compression
  libraries separately before adopting any new third-party dependency.
- **Reproducibility.** Key output by source bytes, transitive dependencies,
  import settings, tool versions, platform and quality profile. Emit validated
  chunk tables with sizes, alignment, integrity checks and dependency IDs.
  Publish atomically. Compare two clean cooks and a one-leaf edit. Stage only
  reachable packs and required shader variants. Keep derived caches disposable.
- **Residency.** Request cells, geometry pages and texture mips by projected
  error, camera velocity and gameplay importance. Bound read, decode, staging
  and upload queues in bytes. Cancel stale work using generations. Keep a
  coarse parent available until its replacement is ready. Publish immutable
  descriptor mappings per in-flight frame. Account for both versions during
  replacement. Test fast reversals, slow media, corruption and eviction.
- **World scale.** Use integer cells with local transforms and camera-relative
  GPU coordinates. Give persistent objects one owning cell and explicit
  cross-cell references. Stream static foliage as compact instance blocks.
  Promote nearby interactive plants to simulation entities and preserve their
  edits when demoted. Test lossless boundary crossings and save/load after edits.

## Graphics and rendering work

### G1 · Make the GPU contracts sufficient

Extend the [portable types](../../Packages/NGIN.Graphics/include/NGIN/Graphics/Types.hpp),
both backends, graph and shader validation together. Land each row with a CPU
failure case and a small native readback before using it in the forest.

| Order | Contract | First test |
| --- | --- | --- |
| 1 | Device feature and limit reporting, format support, memory accounting, timestamp queries and debug labels | Reject an unsupported profile with the missing capability named. Correlate a known GPU workload with a native capture. |
| 2 | Mips, array layers, typed views, ranged copies, sRGB and block-compressed sampling, sampler level of detail (LOD) and anisotropy | Upload one mip while sampling disjoint levels. Check edges, row pitches, fallback formats and untouched levels. |
| 3 | Compute sampled and storage images, read-only depth, multiple color attachments, independent load/store and blend state | Write depth pyramid levels and motion vectors. Validate stale state, overlapping writes and format mismatches. |
| 4 | Graph buffer ranges, image subresources, transient buffers, history imports, queue ownership and lifetime tracing | Compare serial execution without reuse to scheduled execution under delayed completion. Disjoint ranges can proceed independently. |
| 5 | Scalable descriptor tables, per-frame indirection, indirect dispatch and pipeline cache fingerprints | Replace a texture across three in-flight frames. Force exhaustion, stale handles and a rejected cache. Validate bounded recovery. |

Use explicit barriers for isolated provider tests until row 4 can express the
same hazards. Require graph coverage before shipping a feature. Measure heap
placement, transient aliasing and asynchronous overlap independently. Enable
each optimization only where captures demonstrate a benefit.

### G2 · Let a game program the frame

Give each pipeline a view family, immutable scene snapshot, target descriptions,
feature limits, temporal history and a graph builder. Features declare typed
inputs, outputs, queues, lifetime and shader requirements. Only the host owns
submission and presentation. Report missing producers, cycles, incompatible
formats and unavailable features before recording. Export a readable pass
list, dependencies, resource lifetimes, timings and memory peaks.

Prove programmability with three consumers. The 2D game composes tile, sprite,
light and UI passes. The forest uses clustered forward lighting as the first
3D pipeline. A separate example replaces its lighting with a normal visualizer
and inserts an outline pass without changing engine source. Benchmark a
visibility-buffer or deferred alternative on the same fixtures before choosing
another default. Support offscreen, split-screen and editor views without
sharing unrelated histories.

Cook HLSL to DXIL and SPIR-V. Validate member offsets, strides, stage interfaces,
attachment signatures and device limits. Define material templates, parameter
blocks, texture semantics and explicit static switches. Count variants and
fail a cook that exceeds the agreed inventory. Prewarm required pipeline
states. During editing, compile asynchronously and retain the last valid
revision on failure. Rebuild dependent bindings before swapping layouts.

### G3 · Meshlets and GPU visibility

1. Cook indexed geometry into material-compatible meshlets with local vertices,
   triangle indices, error bounds, bounds for animation and optional normal
   cones. Retain an indexed representation for the same clusters. Validate
   reconstructed triangles, seams, winding, degenerate input and quantization
   error. Generate hierarchical levels of detail with crack-free borders.
2. Cull cells, then instances, then eligible meshlets on the GPU per view.
   Select a resident LOD by projected error with hysteresis. Keep child and
   parent choices mutually consistent. Disable cone rejection for two-sided
   leaves and unsafe transforms or deformation. Use separate caster volumes
   for each shadow view. Compare fine culling to whole-instance batching for
   grass and distant crowns.
3. Compact visible IDs into material and pipeline bins. Generate bounded
   counted indexed indirect draws entirely on the GPU. Validate capacities
   before dispatch. Support chunking or a conservative coarser retry on
   overflow. Count retries and fail qualification on silent drops. No CPU
   visibility readback may drive subsequent normal draws.
4. Add hierarchical depth (Hi-Z) occlusion after frustum correctness. For
   reversed depth reduce to the farthest depth using minima, including odd
   edge texels. Use conservative screen bounds and bias. Draw reliable
   occluders, build current depth and retest uncertain or previously occluded
   candidates before final rejection. Skip unsafe near-plane cases. A stale
   pyramid alone cannot hide newly visible objects. Never treat holes in
   masked foliage as solid occluders.
5. Compare CPU and GPU ID sets on unambiguous frustum fixtures. Compare depth
   and object coverage against an unculled reference with identical LOD,
   jitter and wind. Permit conservative extra work. Fail on missing visible
   samples outside a declared raster edge tolerance. Exercise cuts, fast
   rotation, disocclusion, extreme gusts, empty bins and forced overflow.

### G4 · Native mesh pipelines

Implement mesh and optional amplification/task stages, offline profiles,
reflection, native dispatch, indirect dispatch and diagnostics on both
[D3D12](https://microsoft.github.io/DirectX-Specs/d3d/MeshShader.html) and
[Vulkan](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_mesh_shader.html).
Query stage support and device limits independently. Reuse G3 visibility,
materials and asset identities. Sweep legal cluster sizes, workgroup sizes
and output attributes. Measure occupancy, bandwidth, duplication and total
frame cost on each GPU. Keep indexed indirect available on every qualified
profile. Require equivalent coverage and materials on mesh-capable hardware.
Choose the faster path by measured workload, with a manual override for tests.

### G5 · Make the forest hold up in motion

| Work | Review and measurement |
| --- | --- |
| Terrain and ecology | Stream terrain tiles with continuous borders, layered ground materials and detail normals. Scatter by slope, soil, moisture, canopy and exclusion masks. Keep hand-placed landmarks and brush edits stable through regeneration. Inspect repeated silhouettes and cell seams from above. |
| Vegetation | Author trunks, branches, needles, broad leaves, ferns, moss, deadwood and grass at multiple scales. Use species-specific wind response, root anchoring, gust propagation and local bending. Share deformation and alpha tests across depth, shadows, color and velocity. Check close-ups and silhouettes through LOD changes. |
| Shading | Use energy-aware direct and indirect lighting, calibrated base color and roughness, two-sided leaf transmission, filtered normals and coverage-preserving alpha mips. Compare cutout geometry against tighter meshes using overdraw and time per pass. Review shaded bark and backlit leaves at matched exposure. |
| Light and shadow | Start with stabilized cascaded sun shadows, local light clusters, sky lighting, probe-based indirect light, contact shadowing and volumetric shafts. Check offscreen casters, light leaks, shadow crawl and fog history. Budget shadow updates separately. |
| Temporal output | Generate motion for cameras, moving objects and wind at current and prior render times. Add history rejection, temporal antialiasing, exposure, bloom, tone mapping and color grading. Inspect ghost trails, shimmer and disocclusion at native resolution before enabling upscaling. |

### G6 · High-end features and scalability

Use the same route to evaluate paged virtual shadows, virtual texturing,
fine-grained geometry streaming, hardware ray queries or ray tracing for
indirect light and reflections, temporal reconstruction and HDR display
output. Give each experiment a feature query, graph implementation, capture,
fallback, memory budget and image comparison. For ray tracing include
acceleration structure build, update, wind representation and denoising
costs. For HDR validate the full display transform and presentation path.
Require a demonstrated quality or cost gain before enabling any by default.
M4 requires a recorded decision for each experiment. Keep unqualified
features opt-in and out of the reference profile.

## Editor and game development

| Stage | Editor work | Acceptance test |
| --- | --- | --- |
| M1 | Use CLI workspace snapshots, a project browser, hierarchy, viewport, selection, transform gizmo and reflected property inspector. Implement transactions, dirty state, undo and redo before adding more tools. | Dragging creates one undo step. Save, reopen and undo a new edit. Run a cloned play world beside the edit world. Stop releases its jobs, subscriptions and GPU references. |
| M2 | Add dockable panels, keyboard focus, snapping, asset previews, import diagnostics, material parameters, shader errors, prefab overrides and 2D tile painting. | Reimport during play, reject invalid shader edits and retain working content. Test high DPI, input capture, multiple viewports and an editor restart with unsaved changes. |
| M3 | Add picking by stable object ID, pass inspection, GPU timings, residency, culling freeze, bounds, LOD, overdraw and motion-vector overlays. | Select a tree, see why it rendered in each view and locate its source asset. Delayed picking cannot select a recycled object. |
| M4 | Add terrain sculpting, biome and exclusion brushes, scatter previews, per-instance overrides, wind controls and a camera timeline. | Undo one stroke spanning cells, regenerate a biome and verify unrelated IDs and manual edits survive. Record the benchmark route in the editor and replay it in the player. |
| M5 | Add background cook, build, launch, package, logs, crash recovery and project validation. | From a fresh checkout, package both games through the CLI. Open a recovered document without overwriting its original. Run 100 play/stop cycles with bounded memory. |

Use the [UI embedding contract](../architecture/decisions/0004-ui-backend-separation.md).
The runtime renders each viewport into a host-owned target. Add a lifetime-safe
external texture bridge to the UI renderer if needed. Avoid CPU pixel transfers
for viewport display. Keep the editor camera, selection and layout separate
from serialized game state. Test tools through document commands and headless
UI events as well as native interaction.

### A first-class 2D game

Build a small playable woodland platformer from the shared art direction.
Use its own orthographic pipeline, sprite sheets, tile chunks, parallax layers,
pixel snapping and fixed-step movement. M1 covers running, jumping, collision
and a restart. M2 adds trimming, pivots, sprite animation, atlas padding,
stable painter order, batching and camera zoom. M3 adds masks, normal-mapped
2D lights, shadows, particles and a transparent sprite in the forest. M4
completes level editing, sound triggers, gamepad navigation and packaging.

Test overlapping transparent sprites across material changes, pixel edges at
fractional camera positions, tile seams, collision replay and atlas eviction.
Benchmark 100,000 moving sprites with both high and low batch coherence.
Record sorting, upload bytes, draw count and blending cost. Include a small
scene where the renderer must preserve order even when batching would be faster.

### Gameplay beyond rendering

Introduce feature libraries through working game behavior. Start with
action mapping, kinematic movement, terrain and obstacle queries, interaction,
camera control, save state and positional ambience. Keep collision and audio
behind world-facing interfaces with deterministic query fixtures and a silent
backend for tests. Use a fixed-step controller to exercise slopes, moving
platforms and streamed boundaries. Validate save restoration after unloading
and reloading a cell.

After the demo, use the second production project to drive rigid-body physics,
skeletal animation and blending, VFX authoring, an audio mixer, navigation,
AI, scripting and multiplayer replication. For each, define data ownership,
headless behavior, editor workflow, profiling and save compatibility before
selecting a provider. Require an actual gameplay test for each new abstraction.
The forest qualifies a rendering and authoring workflow. It cannot establish
readiness for every game genre.

## Acceptance and performance

### Proposed reference profile

Use Release builds at **2560 × 1440 native, 60 Hz** with fixed scene density,
LOD, lighting, shadows and draw distance. Disable dynamic resolution, frame
generation and upscaling for this comparison. In 01 record the exact CPU,
GPU, memory, storage, OS, driver, power policy, compiler and shader toolchain
for a recommended machine and a constrained machine. Freeze the quality
settings and numeric gates before optimizing. Publish any subsequent change
with its image and performance impact.

| Metric | Initial gate on the recommended machine |
| --- | --- |
| Frame delivery | Uncapped steady traversal p95 ≤ 16.67 ms and p99 ≤ 20 ms. Flag and explain every frame above 33.3 ms. Measure paced delivery, missed refreshes and input latency separately. |
| CPU | p95 critical path ≤ 8 ms including simulation, extraction, streaming coordination, recording and submission. No steady-state per-draw heap allocation or synchronous asset reads on the frame thread. |
| GPU | p95 critical path ≤ 14.5 ms. Start with 1.5 ms visibility and depth, 3 ms shadows, 4 ms surface shading, 3 ms indirect light and atmosphere, 2 ms temporal and post effects, 1 ms UI and copies. |
| Memory | Start with an 8 GiB GPU and 16 GiB system memory profile. Cap tracked GPU allocations at the lower of 6 GiB or 80% of the reported usable budget. Use a configured cap if unavailable. Target ≤ 6 GiB player CPU working set. Track staging, history, transient and retired resources. |
| Streaming | No blocking GPU readback, runtime shader compilation, device-idle waits, missing required cells or unbounded queues in normal traversal. Report cold load, time to first playable frame, request latency, bytes read and missed deadlines. |
| Editor | On the reference grove target p95 ≤ 100 ms from property edit to visible update for an already resident asset. Track editor overhead against the same player view and report cook and shader latency separately. |

CPU and GPU overlap. Measure both timelines and actual frame delivery. Do not
add their budgets or infer frame percentiles from individual pass percentiles.
If the forest misses a gate, freeze the scene, isolate the expensive pass or
asset class and rerun the same route. A lower-quality profile gets its own
results. It cannot replace a failed reference run.

### Evidence required to ship

- **Per change.** Run affected library tests, installed consumer checks where
  relevant, headless world replay, deterministic cook and the smallest
  rendering or UI fixture that covers the change. Add success and failure
  cases. Validate the affected manifests and staged example. Check actual
  link and staged dependency closures for the headless, 2D and player builds.
- **Native correctness.** Run Vulkan synchronization validation and D3D12
  debug and GPU validation separately from timing. Include AMD, NVIDIA and
  Intel in qualification. Record unsupported configurations and feature
  skips. Test lost devices, resize, multiple windows, corrupt packs, rejected
  caches, queue delays and partial submission. Preserve capture diagnostics.
- **Visual review.** Under fixed sun, exposure, seed and camera, approve
  close bark, backlit leaves, a dense mid-distance stand, the canopy against
  the sky and a long vista. Save linear HDR, final output, depth, object IDs,
  motion and reference clips. Set per-shot tolerances from repeated captures.
  Review motion at normal speed and frame by frame for shimmer, ghosting,
  light leaks, popping and streaming holes. Require explicit review of golden
  changes. Track art direction and technical correctness separately.
- **Performance.** Run a 90-second repeatable route with a walk, turn, flight,
  cut and return. Keep a separate continuous traversal for frame budgets.
  Capture cold and warm runs, then five runs of 10,000 warm frames with
  validation off. Report p50, p95, p99, worst, variability and per-pass
  counters. Compare culling off/on, indexed/mesh, serial/parallel and
  streaming frozen/live one variable at a time. Preserve raw traces and
  the run record with engine, submodule and content revisions.
- **Soak and packaging.** Loop for 30 minutes at a reduced memory cap and
  repeat rapid camera reversals. Verify recovery to documented pool limits
  after draining. Run packaged builds offline from a clean location. Require
  zero validation errors, unexplained growth, stale references or silent
  overflow. Ship reproduction instructions and content attribution.

### Decisions that can block a milestone

| Risk | Action and decision point |
| --- | --- |
| Missing native machines or inconsistent drivers | Record the gap in 01. Continue portable development and withhold the affected qualification until a physical run exists. |
| Art supply or redistribution limits | Approve the 32 m reference, species list, provenance and asset sizes before scaling. Maintain a redistributable test pack so CI never depends on private art. |
| Overdraw or shadows dominate despite meshlet gains | Measure masked pixels, shadow coverage and wind cost at M3. Compare tighter geometry, batched clumps, distant impostors and cached shadow updates under the same visual tests. |
| Runtime or editor depends on the forest | Require a clean 2D-only build and a replacement pipeline at M2. Move reusable behavior into its owner and keep forest policy in the example. |
| Scope grows faster than evidence | At each gate, list passed checks, unresolved failures, machines tested and the next limiting measurement. Promote durable decisions to architecture records and move shipped contracts to guides and examples. |

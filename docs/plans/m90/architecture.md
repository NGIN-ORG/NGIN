# M9.0 · From an editable world to streaming pages

**Design proposal, 30 December 2026.** [Current implementation](current-world.md) ·
[Evidence and alternatives](research.md) · [Roadmap](../ngin-engine-forest.md)

The unit of authoring is a decision such as “keep this tree” or “move
this bend”. The unit of generation is a stable region of the world.
The unit of streaming is a page selected for the current view. An artist
should be able to change any one of these without renumbering the others.

## 1. Ownership

```mermaid
flowchart TD
    UI[Native tools] --> C[Editor commands and history]
    A[Optional MCP adapter] --> C
    C --> P[Pending edit]
    P -->|accept| S[Scene with authored recipe]
    P -->|preview| E[CPU evaluator]
    S --> E
    I[Versioned assets and preset definitions] --> E
    E --> D[Preview pages and explanation]
    E --> K[Offline cook and validation]
    K --> B[Published page index and content]
    B --> R[Runtime page reader]
    D --> V[Editor viewport]
    R --> V
    R --> G[Game queries and render extraction]
    T[Save deltas by persistent identity] --> G
```

| Responsibility | Proposed owner and boundary |
| --- | --- |
| Authored state | [NGIN.Scene](../../../Packages/NGIN.Scene/) owns validated value data and references. No workers, live controls, generated populations, or GPU handles in the document. |
| Deterministic evaluation | A CPU library usable by preview, cook and headless tests. Begin privately with the Meadow fixture. Keep generic field and candidate operations independent of Basin species, mesh numbering, camera, editor, graphics and filesystem. Review package extraction when a second world can use the same operations. |
| Editing | [NGIN.Editor](../../../Packages/NGIN.Editor/) owns the session and undo. [NGIN.Editor tools](../../../Tools/NGIN.Editor/) own gestures, command registration, presentation and the MCP adapter. A headless host resolves bounds and available operations from the same world data as a window. |
| Publishing | The optional host cooker resolves pinned assets, validates outputs with the runtime reader and publishes one index. Reuse the [asset cooker's validation and replacement conventions](../../guides/ngin-assets.md#cook-in-memory). Existing mesh packs have no world page record. |
| Consumption | A small read-only runtime reader exposes page data and ground queries. Meadow supplies its stream adapter. [NGIN.World](../../guides/ngin-world.md) continues to own simulation. A baked game can omit the evaluator, graphs, editor and MCP. A 2D game can omit all landscape code. |

This proposal leaves products and public APIs unchanged. The
[Composition Graph](../../architecture/decisions/0008-reproducibility-identities.md)
continues to select tools, actions and packages. Content dependencies
are internal to evaluation. They neither replace the build graph nor
enter its dependency lock. Keep [tooling out of players](../../architecture/decisions/0002-tooling-runtime-separation.md).
An optional game that deliberately generates at runtime must opt into
the evaluator with explicit bounds. Prove the baked route first.

## 2. Document and compatibility

**Recommendation.** Keep one scene as the atomic unit of editing and
undo. Embed small, ordered instance data in a versioned landscape
section. Reference large immutable sources and shared presets by asset
identity and pinned content revision. Keep a project-wide preset change
separate from “edit this instance”. A sidecar per tile would scatter
a single road move across files and obscure undo. Defer that option
until real collaborative editing needs justify a multi-file transaction.

The following are proposed meanings. No new fields, package requirements,
file extensions or commands have been registered.

| Data | Durable meaning | Excluded |
| --- | --- | --- |
| World | Stable world ID, signed XZ extent, metres, Y up, base source, generator versions, world seed and sampling convention | View origin, resident pages and thread count |
| Layers | Stable IDs, explicit order, preset references, parameters, painted deltas or source references, enabled state and falloff | Preview resolution and graph window layout |
| Curves and areas | Persistent anchor IDs, ordered points and tangents, closed boundaries, profiles, crossing decisions and protected footprints | Tessellated triangles and derived masks |
| Landmarks | Typed scene reference or planted ID, attachment mode, exclusion radius, appearance, optional source site | Scene array index, GPU slot and transient ECS handle |
| Overrides | Suppress, promote or replace by original address, including provenance for migration | Nearest-tree guesses |
| Play state | Separate save keyed by world and compatible content revision, tick, persistent target and change | Edits to the author's recipe during play |

**Version policy.** M9.1 should begin with a read-only adapter for
[scene v1](../../guides/ngin-scene.md#optional-landscape-edits-and-camera)
and an in-memory test recipe. Keep existing disk order, cover and biome
semantics, planting quotas, camera keys and generator output unchanged.
Do not smuggle a required road into an ignored annotation. Before
persisting new behaviour, review a scene version bump and a bounded
reader with diagnostics for missing or incompatible recipe revisions.
Older readers must reject required new content. Continue to load and
save unmodified v1 scenes as v1. Upgrade a copy only on an explicit
action, preserve unknown optional authoring data, compare output and
report lost references before replacing anything.

Extending planting beyond the central 1,024 m square needs its own
validation change. Use sparse quotas by signed cell with a per-document
limit and the declared world extent. Keep v1 limits on v1 data. Import
the current valley and trail as a pinned legacy source until a creator
opts into replacements. Avoid generating a second trail on top of it.
Require an explicit conversion of the trail's wear, scatter and terrain
influences together. The final showcase starts from a blank recipe.

## 3. Addresses and reproducible generation

- **Authored** placements, scene objects, anchor points and layers have
  separate typed identities. Moving an authored tree across a boundary
  changes which page emits it. Its ID, asset revision and appearance stay
  fixed. A ground anchor follows the sampled terrain in Y. A fixed landmark
  keeps its transform and protects its pad. An incompatible grade blocks
  acceptance and highlights the offending interval.
- **Generated** candidates have an address consisting of world ID,
  persistent generator instance, layer ID, signed home cell X and Z, and
  slot allocated **before** filtering. For the existing canopy use
  4 m cells and slot zero for an ordinary site. A denser preset declares
  its own grid and slots. A 32 m leaf page groups cells for output.
  Camera LOD, visibility, thread schedule and acceptance order never enter
  identity. A compact lookup key may accelerate comparisons, but a full
  address resolves ties. [The seed study](current-world.md#why-a-tree-seed-cannot-identify-a-tree)
  shows why a random number is unsafe here.
- **Randomness** is independently derived for position, eligibility,
  appearance and each other purpose. Use the complete address, explicit
  seed and a named stream. Adding a tint choice must not advance a
  placement sequence. Keep legacy sampling intact for v1. Reseeding
  proposes a population change. Do not silently reinterpret overrides
  when the distribution, slot layout or address policy changes.
- **Promotion** copies the chosen pose, attachment, appearance seed,
  variant and scale into an authored placement and suppresses exactly
  one original site in the same transaction. An exclusion is only the
  suppression. A source generator can disappear without deleting a
  kept tree. Report orphaned suppressions and overrides in a migration
  diff with explicit keep, remap or discard choices. Block publishing
  ambiguous mappings. Never retarget by proximity.

Use signed floor division and half-open bounds. For 32 m pages,
−0.01 belongs to −1, exactly 0 to 0 and exactly 32 to 1. The positive
outer edge is excluded from placement. Shared boundary *samples* are
readable from both pages at the same global lattice coordinates.
Constrain initial jitter to the home cell. Wider displacements require
declared search bounds and a separate output owner. Resolve spacing
with a deterministic local maximum among eligible neighbours, comparing
priority and then the full address. Avoid recursively accepting a neighbour
only after checking its neighbours. That can propagate across the world.
One local pass may leave less dense pockets. Measure them before adding
another bounded round.

### Example at the corner

Plant maple 9821 at (0.25, 0.25). Its placement belongs to page (0, 0).
All four neighbours of the origin can read its clearance. Keep the
Riverside oak subtree 8002/8003 at (17, 3) as a distinct protected
landmark. Move the central bend from (0, −9) to (0, 9) with fixed
outer anchors. An intermediate curve through the maple is invalid,
but the cursor can continue to the other side. The final curve must
pass clearance and grade checks. Only the proposed result is committed.
The old tread can grow back. A rejected or cancelled move changes no
saved inputs. Repeat with the maple at (0, 0) to test exact ownership.

## 4. Evaluation order

| Order | Output and dependencies |
| --- | --- |
| 1 · Terrain | Read immutable elevation and authored sculpt layers. Evaluate on a canonical world lattice with consistent range, edge policy and triangle diagonal. A brush smaller than a sample warns when it misses every vertex. |
| 2 · Drainage | Derive reaches, catchments and wet areas from terrain and water controls. Store connections explicitly. Freeze the result for this evaluation. |
| 3 · Routes | Evaluate continuous width, signed distance, grade, crossfall and falloff from shared curves. Derive cuts, fills, shoulders and exclusions. Validate roads against drainage, protected pads and slopes. Ask for a crossing decision instead of iterating a feedback loop. |
| 4 · Final surface | Recheck outlets and crossings. Produce consistent elevation, normals, soil, wetness, rock and clearances. Root height, rendered ground, collision samples and walking queries use the same final triangles. |
| 5 · Habitats | Compose zones in explicit priority order with documented blend weights. Generate stand patterns, tree candidates, then understory using the accepted canopy. Reserve authored clearances before thinning. Exclusions override positive density. Empty shapes have zero effect. |
| 6 · Outputs | Publish stable site records, surfaces, instances, coarse summaries and references for downstream consumers. Keep optional explanation data in the tools. A parent stand represents its children without creating new logical trees. |

Initially each preset is a small, versioned set of typed operations.
The M9.6 graph edits the same operations. A node declares inputs, units,
version, determinism, output channels, read radius or global scope,
and which upstream changes invalidate it. Reject cycles, unknown types,
unit mismatches and unbounded work in a local preview. Compile a stable
evaluation order with explicit tie breaks. Keep a density multiplier
separate from a hard rejection. For a selected sample, return rule,
source layer, input, output and first decisive rejection. Recompute a
bounded explanation on demand instead of storing a log for every stem.

## 5. Incremental rebuild and publication

1. Compare old and proposed values. Start with **both** footprints of
   each edited segment, including adjacent spline spans whose tangents
   depend on a moved knot. Expand by width, cut, fill and falloff.
   Include the old and new protection radii of a moved landmark.
2. Walk downstream consumers. Expand by their influence distances,
   composing radii along successive stages. A 2 m shoulder feeding a
   3 m spacing comparison may affect points 5 m beyond the edge.
   Separately request the upstream margins needed to recompute each
   affected output. Reading a neighbour gives no permission to emit it.
   Today's fixed 16 m margin is a useful control, never a proof for a
   new rule.
3. Follow explicit connections for roads, junctions and changed drainage
   basins. Include old and new outlets. Fall back to the full declared
   domain if scope cannot be bounded. Show this before applying a large
   edit. Recompute affected parent summaries and reverse dependencies
   even when the corresponding pages are unloaded.
4. Evaluate immutable snapshots. Tag jobs with document instance,
   revision, preview generation, input versions and requested quality.
   Coalesce newer drags, bound queues, cancel superseded work and reject
   mismatched returns including uploads. A preview never overwrites
   committed pages. Keep the last consistent set visible until adjacent
   replacements and their required summaries can switch together.
5. Cache canonical local inputs and upstream content digests per output.
   Include the producer version, declared units, sampling, target format,
   content-affecting profile and relevant asset revisions. Keep the global
   document revision out of the content key. Identical undo inputs must
   permit reuse even though the revision advances. A global seed change
   invalidates every dependent population.
6. Publish only verified outputs. Runtime paging, picking, walking,
   raster geometry, proxy geometry and ray queries must agree on one
   content version. Reject mixed revisions. A failed or cancelled cook
   retains the last valid index and reports which inputs are stale.

For comparison within a pinned toolchain and target, sort by stable
address, fix random streams, reduce in a defined order, specify rounding
at threshold decisions, use finite values and canonical byte order,
and exclude timestamps, paths, padding and worker IDs. Give a leaf
page a content digest and the ordered index its own digest. Compare
clean and incremental output bytes, then diagnose the first differing
field. Cross-platform floating point identity remains unproven. Establish
integer or quantized decision boundaries and golden cases before using
independently generated worlds for networking.

## 6. Baked delivery and future game state

Use an index with world identity, source revision digest, bounds,
coordinate convention, supported content version and ordered page
references. Each record describes level, extent, offsets, bounded
decoded size, dependencies and content digest. Group small pages into
streamable chunks after measuring seek and rebuild costs. Validate
indices, bounds, sizes, references, duplicate owners and seam samples
before activation. Do not assume one file per tree or page.

Reuse unchanged immutable chunks. Stage new content separately, verify
it with the runtime reader, then atomically replace the index. Retain the
previous set while readers reference it. Budget scratch space before a
cook and reclaim only unreferenced generated chunks. If storage is low,
stop before publication. No format or compressor selection is part of M9.0.

For a felled tree, store a simulation delta against its persistent target
and compatible world version. Reloading a page reapplies the delta.
The recipe remains unchanged. An incompatible world revision requires
an explicit mapping or a rejected save. M11 can replicate authorized
game actions or state against those identities. Editor commands never
become gameplay packets. No transport, replication or prediction work
is proposed for M9.

**First implementation boundary.** Prove signed ownership, suppression,
determinism and local invalidation in CPU tests on the four-tile fixture.
No new persisted schema, visual graph, general plugin ABI, renderer
work or production world cooker is needed to answer those questions.

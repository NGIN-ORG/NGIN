# NGIN engine roadmap

**[M10.10 and M10.11](renderer-parity.md) are ready for review.**
Open the [example scenes](../../Tools/NGIN.Editor/README.md#launch-a-demo)
and press **F5** for project Play. See the [journal](../journal/m1010.md)
for captures, the [lighting controls](../guides/ngin-render-pipeline.md)
for comparisons and the [CPU reference](measurements/m1011-reference.md)
for evidence from the dark corner and colour lab.

**M10.1 through M10.9**

Try the [native studio](../guides/ngin-effects-studio.md), launch the
[playable examples](../../Examples/Engine.EffectsLab/README.md) or inspect
the [timings and tradeoffs](measurements/m10-review.md).

[M9.10.9](../journal/m910.md) remains the native extension baseline.
Try [the six Windows workspaces](../guides/ngin-editor-extensions.md#try-the-samples)
and check [what we verified](measurements/m910-review.md).

[M9.9 in Rowan Mere](../journal/m9.md) remains the landscape baseline.
Try [the crossing in the native editor](../guides/ngin-editor-world.md),
[export a playable world](../guides/ngin-world-cook.md#export-a-world-for-review)
or inspect the [Windows measurements](measurements/m99-review.md).
The [M9.0 design study](m90/README.md) records the original decisions.

[M8.11.5](../journal/m8115.md) records the foliage baseline. The [GI plan](m811-gi-review.md) retains
open questions for a future rendering review. In Sponza, compare
hybrid (**H**), DDGI (**C**) and one-bounce Split RC (**V**).
**P** returns to the surface cache and then fixed probes.

For the [M8.10 shared renderer kit](../journal/m810.md),
try [the same lighting controls](../guides/ngin-render-pipeline.md) in Sponza,
the woodland chapel, Alder Basin and After Hours. Compare both GI methods
with **P** in launchers 01 and 10. Save a light edit in 03 and run 04.

For a Windows lighting check, start in
[the dim Sponza atrium](../journal/m863b.md) and toggle the colored
globes with **L**. Compare the four GI profiles, then open the
[woodland chapel and Sponza](../../Examples/Engine.Meadow/README.md#surface-cache-lighting).
Move the doors, turn off the lanterns and compare the arcade with the
[per-pixel reference](../journal/m86.md). Review the [live stability fixes
and colored emission](../journal/m86-stability.md) and [the first two frames](../journal/m86-refinements.md).
Fly [Alder Basin](../../Examples/Engine.Meadow/README.md#alder-basin)
or watch the [90-second flight](../journal/m85/basin.mp4).
Open the native editor with `-Scene Basin` to pin a viewpoint, visit
another ridge and inspect the active level transitions. Review silhouettes,
shadows and density on the approach and landing before accepting the art.
The [River Tarn](../../Examples/Engine.Meadow/README.md#river-tarn)
and [Pier 07](../../Examples/Engine.Quay/README.md) lighting tests remain available.
The [material and mesh editors](../guides/ngin-editor-assets.md) work through
the [command host and MCP adapter](../guides/ngin-editor-automation.md).
Briar and Mosslight remain independent stylized examples.

| Planning question | Where to look |
| --- | --- |
| What can I test today? | [M8.10 shared 3D rendering](../journal/m810.md), [M8.9.2 contact shadows](../journal/m892.md), [M8.9.1 colour transfer and AA](../journal/m891.md), [M8.9 After Hours](../journal/m89.md), [M8.8.3 exposure and colour](../journal/m883.md), [M8.8.2 indoor lighting](../journal/m882.md), [M8.8.1 tree lighting](../journal/m881.md), [M8.8 sun shadows](../journal/m88.md), [M8.7 editor and diagnostics](../journal/m87.md), [M8.6 diffuse GI](../journal/m86.md), [M8.5 near field](measurements/m85-review.md), [M8 large worlds](measurements/m8-review.md), [M7 lighting and weather](measurements/m7-review.md), [M6 Alder Reach](measurements/m6-review.md), [M5.1 editor review](measurements/m51-review.md) and [M5 Windows players](measurements/m5-review.md) |
| What did we try and learn? | [Illustrated development journal](../journal/README.md) |
| What comes next? | Track [renderer and scene parity](renderer-parity.md) and the [integration journal](../journal/m1010.md). |
| How do tools, plugins and agents work together? | [Editor commands, authoring and networking](ngin-authoring.md) |
| What should the new landscape look like and how will we measure it? | [Reference shots and rendering experiments](ngin-rendering-research.md) |
| Where did the original plan go? | [M0–M5 engineering record](ngin-engine-foundations.md), including the original six changes and graphics tasks |

## M5 Windows review candidate

The [M4](measurements/m4-review.md), [M4.5](measurements/m45-review.md)
and [M4.6](measurements/m46-review.md) reviews trace the development of the
games, editor, GPU visibility and streaming. Briar covers 1,024 × 1,024 m
with a 176 m far plane. Its wilderness survey counted 53,040 trees.
The [M5 record](measurements/m5-win-4080.json) covers a specific Windows
build on an i7-13700KF and RTX 4080. Across five 10,000-frame runs per API
at native 1440p, Briar averaged 225.29 fps on D3D12 and 240.55 on Vulkan.
These results establish a baseline for that content and machine.

**Release qualification remains open.** Keep the following work visible
while independent development proceeds. Close each item with evidence tied
to an exact player, editor, content revision and machine.

- Correlate Vulkan GPU execution, polling, acquisition and presentation for
  the four steady intervals over 33.3 ms and the single-worker tour spikes.
  Retain outliers in the results. Reproduce the D3D12 editor memory growth
  with extra GPU validation and distinguish instrumentation from application
  allocations. Preserve the existing failure threshold.
- Repeat the reduced-budget 30-minute soak on the final packaged revision.
  The long runs preceded the last draw-order and preload changes. The final
  package ran that workload for 60 seconds. Check offline use on a clean host.
- Complete Windows AMD, Intel and constrained-machine checks, physical 1440p60
  pacing, input-to-photon and HDR display qualification. Record unsupported
  configurations. Keep art approval distinct from image-repeatability tests.

## Delivery milestones

M9 begins with a design review. Implementation milestones end with a
reviewable build and a decision about what can safely become a shared
contract. A failed gate stays open even when later experiments start.

| Stage | What becomes possible | Exit demonstration |
| --- | --- | --- |
| M5.1 · Editor commands and MCP | Use every editor action through one discoverable command system. Connect an optional, model-independent MCP plugin. | Two clients and a human edit the same live scene, undo each other's authorized changes and recover from conflicts. An extension appears without adapter changes. |
| M6 · Second production project | Play and edit an original realistic meadow and woodland edge. Use material, mesh and collision tools on cooked assets. | A 32 m scene runs in the native editor, its own player and a headless gameplay replay. Review close-ups in motion, reimport a tree and restore a save. |
| M7 · Lighting and weather | Explore a 256 m ravine with moving canopy shadows, clouds, fog, cliffs and water. Visit a second realistic scene on a wet harbor at dusk. | Walk from shade to sun, fly across the ravine and move indoors from the quay on both Windows APIs. Approve stills and moving shots with measured feature costs. |
| M8 · Large worlds | Expand from a detailed 1 km² sector toward a 15 km² landscape. Test a separate synthetic population at the same extent. | Traverse continuously in both directions, including off-route drops and cold starts. Demonstrate bounded memory, stable detail and measured quality profiles. |
| M8.6 · Dynamic diffuse light | Trace indirect light from the sun, sky, local and emissive sources. | Change the chapel door, inspect Sponza and walk the trail on both Windows APIs. Compare with a per-pixel control and measure frame cost. |
| M8.7 · Editor and diagnostics | Edit streamed terrain, inspect real preview work and navigate detached views. | Save a hill and a tree, reopen in the editor and player, account for 10,000 frames and export an issue report. |
| M8.8 · Sun shadows | Keep close shadows attached through motion and inspect coverage in the player and editor. | Compare the Sponza floor with a fine control, move the chapel door, inspect motion history and time the full flight. |
| M8.8.1 · Tree lighting | Keep shaded branches visible as the camera approaches a tree. | Compare transmitted light at the fork, measure stationary flashes and check leaf edges in wind and motion. |
| M8.8.2 · Indoor lighting | Recover light on thin surfaces and stabilize dark masonry. | Check Sponza with the globes absent, replay the vault path, switch the lamps and move the doors. |
| M8.8.3 · Exposure and colour | Share the SDR display transform across Meadow, its editor preview and Quay. | Match grey on the chart, turn into the aisle and undo a grade in the editor. |
| M8.9 · After Hours | Light a furnished radio repair shop with switchable circuits, diffuse probes and wet glass. | Check the isolated lamp through the shutter, switch off the reflected sign and reopen a saved light edit. |
| M8.9.1 · Indirect lighting and AA | Correct cooked occlusion, move a shadow caster, compare compute and inline traversal and test colour transfer. | Check the lamp-side view without fog, compare a white floor against Cycles and replay the moving bench at four AA settings. |
| M8.9.2 · Shadow detail | Separate shadow resolution and softening from the reconstruction of indirect light. | Compare the sphere shadow to a disc light, measure the grid lines and check the workshop cost. |
| M8.10 · Shared 3D rendering | Choose diffuse transport, local lighting, traversal, shadows and sampling per view. | Switch GI in Sponza and After Hours, check the unchanged controls, then save an editor light edit and replay it. |
| M8.11 · Lighting comparisons | Compare cache, probe and screen-space methods, close walls and foliage. | [Indoor experiments](../journal/m8114.md), [wall study](../journal/m8114a.md) and [vertical canopy pass](../journal/m8115.md). Provider selection remains open. |
| M9.0 · Design review | Choose how creators control generation. | Move a bend, inspect a rejected fern and keep a tree in the [design study](m90/landscape-study.html). No engine changes. |
| M9.1–9.9 · World authoring | Shape terrain, roads, rivers, habitats and landmarks through editable rules. | Create a second landscape without C++ edits, preserve a planted maple and an oak hierarchy, undo and reproduce the cook from a clean checkout. |
| [M10 · Effects authoring](m10/README.md) | Build, debug and budget particle systems using reusable modules and a timeline. | Author windblown seeds, impact dust and waterfall spray. Turn effects off and replay identical gameplay. |
| M11 · Networked game | Run an authoritative multiplayer scenario with optional client prediction. | Two clients interact across streaming boundaries, recover from loss and reconnect to consistent state. The offline game still runs without networking. |

### M5.1 Editor commands and MCP

The [Windows review](measurements/m51-review.md) and [journal](../journal/m51.md)
record the build and its limits. The [windowless session](../guides/ngin-editor-commands.md)
and [native workspace](../guides/ngin-editor-workspace.md) now share command
discovery and undo. Two protocol clients and simulated native input passed
the live handoff. The tests cover the action enum. Audit new direct UI
writes separately. Real assistant applications and a physical operator
review are still outstanding.

Keep the following criteria for every editor extension.

1. Inventory all actions and direct writes. Register read operations for
   documents, objects, assets, views, properties, commands and jobs. Add
   typed selection and transform operations with stable targets, revision
   preconditions, preview, commit, cancel and undo. Drive the inspector,
   gizmo, shortcuts, palette and headless fixture through the same handlers.
2. Cover hierarchy and prefabs, terrain and tile strokes, timeline, selection,
   docking and windows, play, diagnostics, recovery and project jobs. Enforce
   coverage in tests. Require every future tool to register its operations
   before adding a UI binding. Keep a focused interface with contextual
   controls and searchable actions.
3. Ship an opt-in local MCP adapter with scoped reads, explicit write and
   execution grants, previews, structured errors, cancellation and an audit
   trail. Exercise a third-party-style extension and the [parity and failure
   tests](ngin-authoring.md#acceptance-fixture). Preserve human control of
   approvals, dirty files and undo. Verify the player links no editor or MCP
   code.

The [seeded oak and hazel experiment](../journal/m51-trees/README.md)
includes the licence, source recipes, offline renders and a float control.
Carry those controls into the M6 artist-edit and import tests.

### M6 Second production project

The [Windows review](measurements/m6-review.md) records the route, controls,
reimport, collision and replay checks. At tick 540 the separate player,
headless simulation and native preview all reached marker 06. The
[journal](../journal/m6.md) compares early and revised frames. Artist
approval of canopy motion, ground contact and distant silhouettes remains
open. The private tree kit, camera-scale backdrop and CPU material graph
are experiments. Revisit their limits before adopting them for M7 or M8.

The original review criteria follow.

Give the new project a small objective. Follow a meadow path, lift a gate,
cross a fallen log and reach a survey marker. Restore the opened gate after
a save, reload and cell eviction. The game owns interaction, art direction
and camera routes. Compose its own C++ gameplay systems, render passes and
preview extension without depending on the Briar executable or its species,
grid, shaders or controllers.

- **Assets.** Bring original or licensed source assets through a reproducible
  offline cook, starting with two trees, a grass and flower mix, soil, stone
  and a gate. Review the [interchange trial](ngin-rendering-research.md#get-the-source-assets-right)
  before investing in an importer. Test schema migration, missing inputs,
  old scenes and staged packages. Preserve stable object and asset identities.
- **Tools.** Deliver [material and mesh editors](ngin-authoring.md#material-and-mesh-editors)
  with live material instances, typed graph editing, LOD inspection, auto-fit
  primitives, convex hulls and decomposition, static concave collision and
  custom proxies. Prove reimport preserves artist changes. Show a failed
  cook without losing the last working preview.
- **Runtime.** Exercise fixed-step movement, collision queries, an animated
  interaction, input replay and save restoration. Compare editor play,
  standalone and headless results. Verify a replacement rendering pipeline,
  publish a small extension example and document which interfaces the two
  projects actually share.
- **Art.** Approve the meadow edge and under-crown shots at eye height. Check
  leaf transmission, bark relief, grass density, contact shadows, moving
  silhouettes and scale. Resolve asset quality here before multiplying the
  same tree across a map.

### M7 Lighting and weather

The [Windows review](measurements/m7-review.md) covers a resident
landscape, cached and proxy shadows, two reflected surfaces on the quay
and weather commands in the live Meadow provider. Keep the
[screenshots and flight](../journal/m7.md) as controls for M8. The
crests still repeat, fine detail can shimmer, and the workshop uses
authored indirect light. Traced references and broader hardware testing
remain open. The original targets follow.

Build the [ravine shot](ngin-rendering-research.md#what-the-camera-must-see)
with an open slope, shaded rock wall, river and layered ridges. Establish a
physically coherent sun, sky, aerial perspective, volumetric clouds, cloud
shadows, valley fog and wet surfaces. Match depth, motion and wind between
geometry and shadows. Expose sun, weather and quality controls through commands.

Start with stable raster visibility, canopy lighting and a measured shadow
baseline. Compare proxy shadows and caching under wind. Test overcast,
backlight, low sun, rapid turns and motion through shadow boundaries.

Package a second, smaller realistic demo from the [harbor lighting
fixture](ngin-rendering-research.md#lighting-comparison). Walk across wet
stone, open a door to a lit workshop and turn back toward the water. Use it
to judge glass, reflections, artificial lights, indirect illumination and
adaptation. Ship the same baseline on both APIs. Compare traced variants
once acceleration structure costs are measurable. Keep the existing Porto
Lume regression intact.

### M8 Large worlds

The [Windows review](measurements/m8-review.md) and
[illustrated journal](../journal/m8.md) record the playable area, route,
memory limits, image comparisons and frame traces. The detailed landscape
contains 474,244 logical trees on 15.73 km². A separate synthetic load
uses ten million stems. Indexed rendering with clustered crowns remains
the default. Check the [whole-map survey](../journal/m8/atlas.png)
and the held-out ridges when evaluating the first M9.4 habitats.

Retain the original targets below. Visual acceptance, scene diversity
beyond woodland, independent budgets for additional resource types,
and release qualification remain open.

Replace the fixed horizon for this project with hierarchical streaming and
projected-error selection. Preserve silhouette, light, shadow and wind phase
during transitions. Keep coarse parent coverage until fine content arrives.
Compare indexed and native mesh pipelines on the same content. Test clustered
geometry, impostors and voxel proxies before choosing a distant representation.

Run the [scale protocol](ngin-rendering-research.md#scale-without-a-visible-streaming-radius).
Review the 1 km² sector before expanding the authored world to the proposed
15 km² target. Use a separate stress case with the reported Chlorophyll
population of 10 million logical trees. Report the achieved area, resident
and visible work for each world separately. Include many
distinct meshes and materials, arbitrary teleports, low-memory reversal,
two editor views and held-out locations. Review the whole map for diversity
and visible LOD changes. Publish a clean player, editable project, benchmark
routes, image captures, content provenance and reproduction steps.

### M8.5 Alder Basin at walking height

The [journal](../journal/m85.md) compares five matched cameras before
and after the material, tree and grass work. The [Windows measurements](measurements/m85-review.md)
cover native 1440p High, Scalable and Ultra, the synthetic population,
low-memory cuts and the editor. The player and editor share the same
[CC0 surface cook](../../Examples/Engine.Meadow/content/README.md#alder-basin-surfaces).
The texture budget is independent of page residency. Initial load chooses
the mip range for each scan. Demand-driven texture streaming remains open.

Review the blade-to-tuft handoff while walking down the hill, the motion
of individual leaves against the sky, distant crown silhouettes and ridge
detail. Keep visual approval separate from timing and coverage checks.
Repeat these observations during M9.4 habitat review. Keep unresolved art
and performance questions visible when judging the final landscape.

### M8.6 Dynamic diffuse light

The [journal](../journal/m86.md) and [player guide](../../Examples/Engine.Meadow/README.md#surface-cache-lighting)
cover the first three steps. Sponza and the chapel start with surface GI.
Alder Basin retains ambient lighting by default, with surface GI available
for comparison.

1. **M8.6.1** introduced inline triangle queries and out-of-place refits
   on D3D12 and Vulkan, a compute fallback, ray materials and inspection
   views. Sponza provides a familiar indoor control.
2. **M8.6.2** added a bounded world-space surface cache for the changing
   sky and sun. Compare it with the original ambient model and the slower
   128-path still reference.
3. **M8.6.3** added multi-bounce diffuse transport, local lights, emissive
   hits, a chapel with movable doors and a moving forest ray scene.
   The native Basin preview and MCP can switch lighting modes. Check for
   missing shadows near thin walls and lag on fast moves.

The [M8.6.3 follow-up](../journal/m86-stability.md) adds a colored-emission
gallery and a live sequence test. Use it alongside the still reference
for future changes. Inspect the receding arcade floor, the color on stone
when toggling emission and the time it takes the vault to settle.

The [next review](../journal/m86-refinements.md) covers off-screen
secondary hits, extra paths on newly visible surfaces and sky through
leaves. Compare the default hardware budget with `--rays 4` during turns.
Check the moving shadow edge with `--sun-sweep 24` and the response to
switching the lamps off before accepting this lighting profile.

**M8.6.3b** separates direct local light from the bounce cache, guides
new paths using previous samples and stabilizes history on curved surfaces.
Use `--demo sponza --shot shadows` as the interior control. Keep the
[before and after sequences](../journal/m863b.md) and the original
exposure when evaluating the next lighting solution. Report per-profile
time and noise in shadowed regions as well as total frame time.

**Deferred research.** M9 can proceed independently of the Radiance
Cascades experiment (M8.6.4) and the choice between GI implementations
(M8.6.5). Revisit them if a scene exposes a limitation worth the cost
of a second approach.
The [lighting comparison plan](ngin-rendering-research.md#lighting-comparison)
preserves the tests for that decision.

### M8.7 Editor and diagnostics

The [journal](../journal/m87.md) records the failed control, corrected
world, placement and timing tests. The [live command guide](../guides/ngin-editor-automation.md#inspect-a-streamed-world)
describes provider counters and editing limits. A working copy can keep
its streamed identity across renames. Upgrade older Basin copies with the
root annotation `"meadowBasin": true`.

### M8.8 Sun shadows and image stability

The [journal](../journal/m88.md) compares the original maps, an indoor
split and close landscape coverage. [Meadow controls](../../Examples/Engine.Meadow/README.md#sun-shadows)
include raw sun visibility, overlap, history and spatial comparisons.
Both native previews need a rebuild for ABI 8. The provider opts in to
two extra views through `supportsSunViews`. The [existing overlay command](../guides/ngin-editor-automation.md#inspect-a-streamed-world)
also selects them. The dark-room lighting study remains a separate proposal.

### M8.8.1 Tree lighting and leaf motion

The [journal](../journal/m881.md) separates the influence of solid GI
proxies from frame-to-frame leaf coverage. The [tree lighting controls](../../Examples/Engine.Meadow/README.md#tree-lighting)
reproduce both views. The extra mask samples remain optional. The
workstation was in concurrent use during timing runs, so the 5% GPU cost
goal still needs a controlled measurement.

### M8.8.2 Indoor lighting

The [indoor journal](../journal/m882.md) tracks corner recovery, diffuse
history and optional contact shading. Both APIs cleared the large-jump
targets. Small changes remain when returning to the same point in the
chapel. The repeated-pose target and controlled performance check remain
open. See [the controls](../../Examples/Engine.Meadow/README.md#indoor-lighting-checks).

### M8.8.3 Exposure and colour

The [display study](../journal/m883.md) covers AgX, ACES 2.0, Khronos
Neutral, automatic exposure, grading and bloom. See the [editor and
player controls](../guides/ngin-post-processing.md). Default scenes
retain Classic and manual exposure. Dedicated performance confirmation,
local zones and HDR output remain open.

### M8.9 After Hours

[The shop](../../Examples/Engine.AfterHours/README.md) shares its renderer
between the player and lit editor preview. [The journal](../journal/m89.md)
records the shutter leak, circuit controls, clustered lighting tests,
probe comparisons and a candidate use for NVIDIA NRD. The [measurements](measurements/m89-win-4080.json)
include both Windows backends. General moving casters, arbitrary transparent
intersections and independent performance confirmation remain open.

### M8.9.1 After Hours follow-up

[The bin and colour lab](../journal/m891.md) isolate material occlusion,
light selection, two diffuse passes and rough reflections. After Hours can
run its probe solve without inline ray queries. One translated group and
the shutter can move independently. [Windows measurements](measurements/m891-win-4080.json)
include both traversal paths and a moving-edge comparison. Remaining checks
include physical hardware without ray queries and indirect colour in deep
contact shadows. General mesh animation and other demos remain separate.

### M8.9.2 Shadow detail

[The sphere close-up](../journal/m892.md) measures shadow coverage and
gradients in a shaded patch. After Hours requests compact 1024² faces and
a bounded contact-hardening filter. The shared lighting defaults remain
unchanged. [Windows results](measurements/m892-win-4080.json) include
the cost of wider interpolation and a direct shadow ray experiment.
The penumbra is still bounded and colour transfer in deep shade remains
weaker than the offline reference. Adaptive spatial subdivision remains open.

### M8.10 Shared 3D rendering

The [journal](../journal/m810.md) compares the original frames, two diffuse
providers, red paint against Cycles and the cost of switching a live preview.
The [guide](../guides/ngin-render-pipeline.md) identifies the shared modules,
the two remaining frame loops and the [Windows measurements](measurements/m810-win-4080.json).
Meadow still limits bounce to four local point lights. Thin-wall visibility,
selective relighting and testing physical hardware without inline ray
queries remain open.

### M8.11 Lighting experiments

The [first comparison](../journal/m811.md) led to
[DDGI with screen-space contact detail](../journal/m8114.md), a
[wall-distance investigation](../journal/m8114a.md) and the
[close foliage fix](../journal/m8115.md). Revisit the foliage timing
on a quiet machine before changing cost targets. These studies leave
provider selection separate from world authoring.

### M9 Directed world authoring

**Exit test.** A creator opens a blank project, shapes a landscape at
least as large as Alder Basin, arranges a playable route, and packages
the result without editing engine or game C++. The second landscape
must have its own layout, habitat transitions and landmarks. A clean
checkout must reproduce the approved result. The stages below retain the
original review goals. The [implementation record](../journal/m9.md)
and [test results](measurements/m99-review.md) distinguish demonstrated
behavior from the remaining targets.

| Stage | What the creator can review | Gate |
| --- | --- | --- |
| M9.0 · Research and design | [Compare workflows and try the bend](m90/README.md) | Decide how to identify, regenerate and edit a world. Stop before implementation. |
| M9.1 · Generation foundations | Inspect a reproducible four-tile fixture with a simulated road footprint. | A v1 control, stable signed addresses, one owner per candidate, independent worker order, stale job rejection and full vs local equivalence. |
| M9.2 · Terrain | Sculpt, smooth, flatten, erode and paint material masks in perspective and plan. | Review versioned persistence first. Save, reload and undo. Match sampled ground, walkable surface and seams. |
| M9.3 · Splines and roads | Draw and reroute a path with profiles, shoulders, junctions and exclusions. | Restore the abandoned verge. Show impossible grades and crossing conflicts. Keep both authored landmarks. |
| M9.4 · Habitats | Paint zones with falloff, priorities, environmental rules, gaps and age groups. | Explain an accepted tree and a missing fern. Preserve a sightline and distant cell contents. |
| M9.5 · Water | Shape rivers, lakes, banks and crossings with connected drainage. | A moved outlet changes the correct catchments. A material edit stays local. |
| M9.6 · Rule graph | Open a preset, inspect masks, replace a typed rule and reuse the recipe. | Graph and preset produce identical results. Reject cycles and incompatible units. |
| M9.7 · Art direction | Keep or move one generated result, protect a pad and migrate overrides. | Survive reseeding and generator changes. Resolve orphaned references explicitly. |
| M9.8 · Cook and package | Rebuild changed content and stream validated pages. | Identical clean and incremental bytes for pinned inputs, bounded disk use, cancellation recovery and a player without authoring tools. |
| M9.9 · Independent landscape | Make and explore a second world from a blank recipe. | Native and command workflows, independent replay, held-out views, on-foot and aerial captures, package and performance review. |

The [fixture and proposed budgets](measurements/m90-review.md) remain the
comparison point. Outstanding M9.9 checks include repeating the paired
D3D12 timing on an idle desktop and reviewing shoreline fit, graph reuse
and the release packaging workflow.

### M9.10 Third-party editor extensions

**M9.10.9 delivered.** The [original study](m910/README.md) proposed
separating documents and commands from the tools that edit them. A trusted
DLL can now add menus, shortcuts, dynamic docks, inspectors, scene overlays,
preview images, versioned JSON documents and semantic commands. Agent
access is an explicit host choice. The CLI stages selected physical plugin
products for named package exports.

We built the sample tools outside the checkout against one public header.
The material inspector shares the stock recipe history, the spline tool
works with Landscape compiled out and two particle views share a document
that cooks and replays without the editor. See the [journal](../journal/m910.md),
[SDK guide](../guides/ngin-editor-extensions.md) and
[Windows checks and remaining limits](measurements/m910-review.md).

### M10 Effects authoring

**Review stop at M10.9.** The [design study](m10/README.md) started
with a full pool hiding missed births. The [native tools](../guides/ngin-effects-studio.md)
now expose that loss per emitter. Two documents can be targeted independently,
including through MCP. [Portable programs](../guides/ngin-effects.md) replay
without graphics. The CPU reference and sorted particles are the default.
Use [Effects Lab](../../Examples/Engine.EffectsLab/README.md) to compare
ballistic compute, mixed resolution and volume variants. The
[journal](../journal/m10.md) covers the workshop and trail integrations.
See [measurements and remaining limits](measurements/m10-review.md) before
choosing a performance profile.

### Longer-term integration

| Later deliverable | Prepare now | Defer until there is a consumer |
| --- | --- | --- |
| [Particle and effects editor](ngin-authoring.md#particle-and-effects-editor) | Share graph editing, curves, commands, preview and diagnostics. Give wind, light, depth and gameplay events explicit owners. | Multi-emitter timeline, CPU and GPU simulation, events, ribbons, mesh particles, local volumes and scalability controls. |
| [Networking](ngin-authoring.md#networking-preparation) | Preserve ticked inputs, authority boundaries, save and restore, persistent identity and headless simulation. Keep editor commands separate from game messages. | Transport choice, replication, interest management, prediction, reconciliation and dedicated hosting. |

Add rigid bodies, skeletal blending, spatial audio and mixing, navigation,
AI and scripting when a playable interaction needs them. For each, demonstrate
a small game behavior, an editing workflow, a headless or disabled mode,
profiling and save compatibility before stabilizing the provider interface.

## Product boundaries

Keep the [original ownership rules](ngin-engine-foundations.md#architecture-and-ownership)
and [tooling separation](../architecture/decisions/0002-tooling-runtime-separation.md).
Use C++23, the appropriate NGIN.Base facilities and existing package boundaries.
Keep one physical product per project. The Composition Graph resolves the build.
Games and tools compose their runtime behavior independently.

- Scene stores authored data. Assets and the host cooker prepare portable
  content. [World](../guides/ngin-world.md) owns simulation. Extract immutable
  state for optional [renderers](../guides/ngin-renderer.md). Editor and
  player use the same runtime inputs. Keep authoring metadata out of the hot
  path and DCC tools, project tooling and agent adapters out of players.
- Graphics providers expose capabilities. RenderGraph schedules passes.
  Games choose their pipelines and individual features. Preserve the existing
  [Graphics adoption gates](ngin-graphics-proposal.md#what-must-pass-before-adoption).
  New dependencies, file formats and public plugin interfaces need separate
  review before adoption. Research links here imply no provider selection.
- Keep a build matrix for [headless replay](../../Examples/Engine.Replay/),
  [independent 2D and 3D players](../../Examples/Engine.Scene/README.md),
  [Mosslight](../../Examples/Engine.Woodland/PLAY.md),
  [Briar](../../Examples/Engine.Forest/PLAY.md), [mixed views](../../Examples/Engine.Mixed/README.md)
  and the new game. Check staged files and linked dependencies. A 2D game
  must be able to omit every landscape feature.

## Quality and performance gates

Ship a usable daylight configuration with the new game. Offer one preset
choice and let a project override individual features, budgets and providers.
Show the time, memory, dependencies and fallback for each option. Disabling
a feature removes its passes, allocations and required shader variants.

| Proposed profile | Intended use | Evidence required |
| --- | --- | --- |
| Scalable | Constrained systems, indexed geometry, coarser streaming, simple sky and fog | Same gameplay, readable silhouettes, measured memory and declared reductions |
| Balanced | Default realistic scene, native 1440p60, raster visibility, moving shadows, atmosphere and bounded indirect light | Pass the reference gates on named hardware with and without optional mesh shaders where supported |
| Ultra | More geometry, finer shadows, denser volumes, optional traced lighting and reflections | Separate native results, feature deltas and motion review. Publish reconstruction and generated frames separately. |
| Offline reference | High-sample lighting and full-detail crops | Convergence checks and recorded differences from runtime inputs |

Retain the [full acceptance checklist](ngin-engine-foundations.md#acceptance-and-performance).
Freeze content, camera, toolchain, hardware, driver and profile before timing.
The following are proposed gates for the new game. Its performance is unmeasured.

- **Delivery.** Native 2560 × 1440, no upscaling, dynamic resolution or
  generated frames. Require steady p95 ≤ 16.67 ms and p99 ≤ 20 ms. Flag and
  explain every interval over 33.3 ms. Measure display pacing separately.
- **Critical paths.** CPU p95 ≤ 8 ms and GPU p95 ≤ 14.5 ms. Measure overlapping
  timelines independently. On the 8 GiB GPU and 16 GiB system profile, cap
  tracked device allocations at the lower of 6 GiB or 80% of usable budget
  and target a player working set ≤ 6 GiB. Keep resident editor changes at
  p95 ≤ 100 ms to visible update. Report cook latency separately.
- **Reproduction.** Record cold starts, five warm 10,000-frame traversals,
  a 90-second review route and a 30-minute reduced-budget soak on the final
  package. Preserve raw traces and report per-pass costs, frame percentiles,
  worst cases, streaming deadlines and peak memory. Run D3D12 and Vulkan
  validation separately from timing.
- **Fidelity.** Require approved reference clips, held-out routes and zero
  unexplained holes, density jumps, flicker or history trails. Freeze image
  and temporal tolerances before evaluating changes. Compare against Unreal
  only with [matched content and settings](ngin-rendering-research.md#promote-only-with-evidence).

Maintain a [journal entry](../journal/README.md#how-to-keep-the-record) during
each milestone, including screenshots, failed trials and research decisions.
Attach each review under `docs/plans/measurements/` with revisions, what
passed, what failed, machines tested and the next limiting measurement.
Promote proven behavior to guides and durable architectural choices to
decision records. Keep open questions and rejected experiments in the notes.

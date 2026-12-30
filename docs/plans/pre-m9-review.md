# Pre-M9 review · Lighting, tools and world editing

29 December 2026 · [Roadmap](ngin-engine-forest.md) ·
[Windows experiments and screenshots](../journal/pre-m9.md)

**Follow-up.** [M8.7 results and screenshots](../journal/m87.md) cover
steps 1–3. [M8.8](../journal/m88.md) covers the sun shadow study in step 4.
[M8.8.1](../journal/m881.md) follows up on black branches and leaf shimmer
in Alder Basin. [M8.8.2](../journal/m882.md) revisits sharp corners and
low-light noise in the chapel and Sponza. [M8.8.3](../journal/m883.md)
adds a shared display transform and a scene-wide exposure policy.
[M8.9 After Hours](../journal/m89.md) records step 5, including the
closed-shutter test, the reflected sign and worst-case light overlap.
[M8.9.1](../journal/m891.md) follows the bin material into the lighting
cache, compares against Cycles and tests moving shadows, AA and compute traversal.
[M8.9.2](../journal/m892.md) revisits local shadow edges, probe interpolation
and the cost of tracing soft shadows on the lab floor.
[M8.10](../journal/m810.md) shares lighting and view controls across the
two scene families. Use the [current rendering guide](../guides/ngin-render-pipeline.md)
for supported options and limits.
The measurements and implementation links below describe the original review.

**Recommendation.** Keep M8.6.3b surface GI. First fix misleading diagnostics
and invisible edits. Make everyday navigation comfortable and improve sun
shadows before artists start judging landscapes in this viewport. Then use
one small furnished interior to prove that authored lights, glass and
darkness work together. Keep the rendering work bounded so M9 can start.

These are proposed work packages. The two P0 items protect correctness.
The P1 items are high-value improvements to deliver before M9 if possible.
The light counts, timing targets and interaction choices below are proposals.

| Order | Work | Evidence to bring to review |
| --- | --- | --- |
| 1 · P0 | Trustworthy diagnostics and a tiny demo overlay | Complete frame accounting on a long flight, meaningful editor metrics, one reproducible issue report |
| 2 · P0 | Make existing landscape edits visible and reversible | Change a four-tile corner, save, reopen, undo in the editing session and compare with the player |
| 3 · P1 | Navigation, icons and common actions | Complete a placement and inspection task from a detached viewport without hunting through menus |
| 4 · P1 | Sun shadows and image stability | Matched stills and live motion at walking height, through a doorway and above the canopy |
| 5 · P1 | Reusable local lights, transparency and a dark room | A small authored room with a moving blocker, glass, neon and a true lights-off state |

Steps 1–3 can proceed together. Start measuring shadows as soon as the
timing path is reliable. If step 5 grows beyond one room, move further
light scaling and advanced transmission to later research. Roads and
biome tools depend directly on step 2.

## What NGIN actually renders

NGIN has several rendering paths. A capability in one example does not
automatically reach other games, the cooked viewport or its preview plugins.

| Path | How shading works | Lights today |
| --- | --- | --- |
| [Stock 3D](../../Packages/NGIN.Renderer.3D/shaders/Surface.ps.hlsl#L26) | Forward shading with a fixed key, sky fill and optional metallic-roughness material shading | **0** dynamic local slots. The key direction is hard-coded. |
| [Meadow](../../Packages/NGIN.Renderer.Terrain/src/Renderer.cpp#L931) including Alder Basin, chapel and Sponza | Forward sun and material shading. With surface GI, extra normal, diffuse and motion targets feed a later diffuse and local-light resolve. This is a hybrid forward path. | One sun plus **4** local slots total. Chapel sets four lamps. Sponza sets four spherical emitters in `shadows` and `emission`. Basin supplies none. |
| [Briar](../../Packages/NGIN.Renderer.Woodland/shaders/Lights.cs.hlsl#L6) | Clustered forward, in the Forward+ family. Compute builds a 32 × 18 × 16 grid of masks. | [Up to 32 visible lanterns](../../Examples/Engine.Forest/src/Route.cpp#L335) across the scene, with unshadowed local diffuse. A collectible has its own effect. |
| [Pier 07](../../Packages/NGIN.Renderer.Waterfront/shaders/Lamp.hlsli#L52) | Custom forward shading with planar reflections, wet glass and bloom | Eight hard-coded light positions across branches. Up to four inside or seven outside. Only the pendant uses a shadow map. |

There is no general deferred material pass or common light capacity.
The [scene document](../../Packages/NGIN.Scene/include/NGIN/Scene/Document.hpp#L34)
has no typed light component. [Meadow's four slots](../../Packages/NGIN.Renderer.Terrain/include/NGIN/Renderer/Terrain/Radiance.hpp#L28)
share one lamp or sphere mode. [Local shading](../../Packages/NGIN.Renderer.Terrain/shaders/LocalLight.hlsli#L1)
uses one visibility ray per contributing light at a sampled receiver.
It adds diffuse illumination without a local specular lobe. The
[receiver weight](../../Packages/NGIN.Renderer.Terrain/shaders/Receiver.hlsli#L14)
fades from 44 to 55 m on architecture and 24 to 40 m elsewhere, which
also attenuates this direct term. A changed light array invalidates the
[GI history](../../Packages/NGIN.Renderer.Terrain/src/SurfaceCache.inl#L310)
and [tile history](../../Packages/NGIN.Renderer.Terrain/src/Renderer.cpp#L1055).
Moving neon can therefore disturb an unrelated dark corner.

## 1 · Make performance and failures visible

The [flight recheck](../journal/pre-m9.md#the-cost-of-the-larger-maps)
found 2,000 frame intervals but only 661 GI timings. The
[graphics API](../../Packages/NGIN.Graphics/include/NGIN/Graphics/Graphics.hpp#L215)
retains the latest 2,048 completed command-list samples. Meadow submits
several lists per frame and [drains once at exit](../../Examples/Engine.Meadow/src/Player.cpp#L1190).
The whole-frame p95 is usable. Treat that GI distribution as partial.
The first 100 intervals also missed the 16.67 ms goal at p95.

- **Player.** Show a quiet top-right `109 FPS   9.2 ms` in interactive
  demos. Use a rolling window of successful Present intervals, reset
  after a pause or resize, and update the label four times per second.
  F3 cycles compact, graph and off. Keep it outside exposure and history.
  Suppress it in benchmark, replay verification and reference captures.
  Reuse [Briar's timing loop](../../Examples/Engine.Forest/src/main.cpp#L612).
- **Graph and diagnostics.** Drain without waiting during play. Tag frame,
  queue, pass and warm-up. Show CPU submission, GPU work and Present
  intervals separately. Measure near and far shadow draws, lighting,
  transparency, GI, atmosphere, resolve and UI. Report missing results
  explicitly. Expose provider, age and availability through
  [view.diagnostics](../../Tools/NGIN.Editor/src/HostCommands.cpp#L534)
  alongside streaming, light overflow, memory use and hitch markers.
- **Debugging.** Reuse [NGIN.Log sinks](../../Dependencies/NGIN/NGIN.Log/docs/Sinks.md)
  with bounded in-memory history and optional rotating files. Filter by
  severity and subsystem. Group repeated messages and preserve counts.
  Include device-loss information, validation messages, shader errors,
  asset IDs and stalled jobs. Export the last frames, camera, scene and
  build hashes, backend, driver, quality flags and sanitized log on demand.
  Omit secrets and absolute user paths. Keep the player independent of
  editor libraries.

**Pass when** a 10,000-frame run accounts for every expected sample or
flags the gap, the overlay agrees with the trace, and a lit editor view
shows valid provider counters. Test resize, shader failure and disabled
GPU timers. Measure overhead with the overlay off and on.

## 2 · Trust the terrain under the cursor

The [live test](../journal/pre-m9.md#the-tree-that-survived-save-but-never-appeared)
saved a 4 m raise and a maple. Ground height and the reopened image stayed
identical. The preview selects streaming by [document name](../../Tools/NGIN.Editor/src/ScenePreview.cpp#L81).
[Basin generation](../../Examples/Engine.Meadow/src/TileStream.cpp#L29)
never consumes the edits. [Placement](../../Tools/NGIN.Editor/src/Interaction.cpp#L260)
uses a flat or focus plane. [Planted trees](../../Packages/NGIN.Scene/include/NGIN/Scene/Landscape.hpp#L57)
are limited to [−512, 512) m on both axes with eight per 16 m cell.
The streamed map is 3,072 × 5,120 m.

1. Make provider identity stable across renames. Advertise supported edits
   and bounds in both the editor and MCP. Until supported, disable a write
   with a reason and preserve existing data. Never silently clamp a tree.
2. Share a terrain query between brush preview, ground snapping, picking,
   placement, streamed generation and the player. Preserve manual IDs.
   Invalidate affected tiles plus their neighbor margin. Reject stale
   worker results by recipe revision. Keep schema expansion a separate
   design decision with migration tests.
3. Test a disk crossing four cells and a tree near the seam. Inspect a
   sloped prop, undo and redo, save and reopen. Compare local and clean
   cooks, unchanged distant tiles and stable IDs. Target ≤100 ms p95
   for visible edits to resident tiles. Leave full road and biome rules
   to [M9](ngin-authoring.md#directed-procedural-worlds).

## 3 · Remove friction from the editor

[Flight already exists](../../Tools/NGIN.Editor/src/Controller.cpp#L967).
Shift and RMB are required on every update while the pointer is inside
the viewport. The wheel already adjusts speed between 0.5 and 128 m/s.

| Gesture | Proposed behavior |
| --- | --- |
| Hold RMB in perspective | Look and fly with WASD, Q/E vertical. Wheel changes speed and briefly displays m/s. Consume W and E before transform shortcuts. |
| Release RMB without movement | Open the context menu at the hit. Suppress it after looking, flying or using the wheel. |
| Shift + RMB drag, middle drag | Orbit selection, pan. Preserve 2D pan, play input, brush gestures and text editing. |
| Right-click hierarchy, asset or viewport | Select the target if needed, preserve an existing multi-selection on a member, offer only relevant actions such as frame, duplicate, rename, place, inspect or delete. |
| Double-click | Frame a hierarchy item, open an asset in its editor, maximize or restore a dock tab. |

Latch capture to the initiating window through viewport edges. Release on
focus loss, Escape, capture loss or close. Extend [controller tests](../../Tools/NGIN.Editor/tests/ControllerTests.cpp#L92)
to cover floating panels and gesture conflicts. Bind actions through the
same validated commands and undo path used by MCP.

The [editor capture](../journal/pre-m9/editor.png) shows several similar
curved arrows and tiny scale handles. Replace the [hand-built variations](../../Tools/NGIN.Editor/src/Panels.cpp#L877)
with one grid, consistent strokes and distinct rotate, reset, reload,
snap and docking shapes. Use larger hit areas. The current [footer hints](../../Tools/NGIN.Editor/src/Panels.cpp#L1149)
can disappear behind status messages. Add anchored tooltips after about
450 ms with the action, shortcut and disabled reason. Dismiss on input.
Check keyboard access, detached windows and 100%, 125%, 150% and 200% DPI.

## 4 · Improve sun shadows without adding trails

The [projection already snaps to texels](../../Packages/NGIN.Renderer.Terrain/shaders/Daylight.hlsli#L42).
[Near visibility](../../Packages/NGIN.Renderer.Terrain/shaders/SunVisibility.hlsli#L10)
uses 16 weighted depth comparisons and slope-dependent offsets. The wide
map uses four comparisons. They blend across the outer 18% of the near
map. In Basin both maps follow the eye and [redraw every frame](../../Packages/NGIN.Renderer.Terrain/src/Renderer.cpp#L887).
At 2048² the light-plane texel spans 4.10 cm across the 84 m near map
and 29.30 cm across the 600 m wide map. In Sponza the spans are 60 and
360 m, giving 2.93 and 17.58 cm. Projection on steep surfaces can stretch
them further.

**First experiment.** Keep the existing maps as a control. Add a snapped
16 m near region at 2048², about 7.8 mm per texel and 16 MiB of raw D32.
Fit depth to include off-camera blockers, blend over the boundaries and
test receiver-plane bias on slopes. Separate the three extents from the
current [radius-based mode switch](../../Packages/NGIN.Renderer.Terrain/src/Renderer.cpp#L589).
Measure extra caster draws before accepting a third level. Compare it
with redistributing the existing two maps indoors. The trail test measured
+1.65 ms median frame time and +96 MiB when both maps went to 4096².
[Microsoft's cascade guide](https://learn.microsoft.com/en-us/windows/win32/dxtecharts/cascaded-shadow-maps)
explains blend regions, filtering and bias.

**Next experiment.** Start with deterministic filtering. Compare bounded
contact hardening on hero surfaces using a blocker search and variable
filter radius. Keep masked leaves on the simpler path. A short screen-space
contact trace can recover grass and prop details. Fade at screen edges and
preserve the world shadow for off-screen casters. Test these separately.
[NVIDIA PCSS](https://developer.download.nvidia.com/shaderlibrary/docs/shadow_PCSS.pdf)
and [Bend Studio's production technique](https://www.bendstudio.com/blog/inside-bend-screen-space-shadows/)
motivate those tests. Defer virtual shadow pages until wind and streaming
invalidation are measured. [Epic's analysis](https://dev.epicgames.com/documentation/en-us/unreal-engine/virtual-shadow-maps-in-unreal-engine)
documents the deformation cost and the noise tradeoff from sampling penumbrae.

**Image stability.** Meadow already applies [edge smoothing, depth contact,
shafts, exposure and a film curve](../../Packages/NGIN.Renderer.Terrain/shaders/Finish.ps.hlsl).
The current contact multiplier affects the whole HDR image. Restrict any
replacement occlusion to the appropriate diffuse environment contribution.
Protect emission, direct highlights and already occluded GI. Compare a
depth-aware spatial filter against [Intel's XeGTAO](https://github.com/GameTechDev/XeGTAO)
only if residual grounding problems justify it.

The [live landscape resolve](../../Packages/NGIN.Renderer.Terrain/src/TileRenderer.inl#L273)
can reuse up to [92.5% history](../../Packages/NGIN.Renderer.Terrain/shaders/Reconstruct.ps.hlsl#L57)
at a stable pixel. Authored Basin previews and settled captures skip that
resolve. GI has separate history. Keep a native spatial control, compare
[SMAA](https://www.iryoku.com/smaa/) against the current edge filter, and
verify previous wind positions and coverage through LOD changes. Reduce
reuse on changing shadow edges, glass, bright emitters and newly exposed
surfaces. Inspect history weight and rejection reasons. See the [TAA
survey](https://research.nvidia.com/labs/rtr/publication/yang2020survey/)
and [AMD's reactive mask guidance](https://gpuopen.com/manuals/fsr_sdk/techniques/super-resolution-upscaler/).

**Pass when** a straight blocker, stair, branch and door retain contact
through a slow slide, rapid reversal, cut, low sun and wind. Compare raw
visibility, final color, stationary flicker and residual trails at 1, 2,
4 and 8 frames after an occluder moves. Include live player and editor,
both Windows APIs and the opening flight separately. Start with a proposed
≤0.75 ms incremental GPU budget on the trail. Keep the [whole-frame
targets](ngin-engine-forest.md#quality-and-performance-gates) at native
1440p, p95 ≤16.67 ms and p99 ≤20 ms. Confirm on a second device before
making a broad performance claim.

## 5 · Test a furnished room after closing

Build a small **closed repair shop** with a shuttered street window,
two panes of glass, a luminous sign, tool shelves, cables, a brushed-metal
bench, dark rubber, a wet threshold and a door into a black storeroom.
Move a work lamp behind the door, swing the sign into reflection, kill
the mains and leave one emergency strip. Make all lights independently
switchable in the player and through editor commands. Use the same
assets and camera in both. This scene should reveal problems that a
daylight forest hides.

- **Light transport.** Separate sky and sun, including true zero.
  [Intensity currently stops at 0.1](../../Examples/Engine.Meadow/src/Player.cpp#L416)
  and [the sky shares its scale](../../Packages/NGIN.Renderer.Terrain/shaders/Weather.hlsli#L9).
  Lock exposure, inspect linear luminance before the film curve and check
  a black patch, dark material detail and the saturated sign. Add optional
  restrained HDR bloom after the lighting is correct. Compare bloom off
  and on. Keep exposure adaptation optional. [Filament's exposure and
  emissive model](https://google.github.io/filament/Filament.html) is a useful control.
- **Many local lights.** Prototype a shared clustered forward path using
  Briar's grid as a starting point. Shade point and spot lights with
  diffuse and specular response even with GI disabled. Maintain separate
  direct, shadow and bounce budgets. Test 32, 128 and 512 visible lights,
  uniform and deliberately overlapping. Start with four shadowed lights,
  then eight. Track cluster occupancy, overflow, mask memory, shadow faces
  and worst frames. Never silently discard a light. Compare against a
  brute-force small scene. The [current graphics contract](../guides/ngin-graphics.md#shaders-windows-and-ui)
  supports sampled texture lists in fragment shaders. Structured lists
  would require a backend and validation change. [Clustered shading](https://research.chalmers.se/en/publication/161725)
  supports sharing spatial assignment across materials. Reserve
  [ReSTIR for many shadow maps](https://research.nvidia.com/labs/rtr/publication/zhang2025many-light/)
  for a demonstrated scaling problem.
- **Glass and coverage.** The stock [cooked materials](../../Packages/NGIN.Assets/include/NGIN/Assets/Material.hpp#L32)
  support cutouts and the [stock shader](../../Packages/NGIN.Renderer.3D/shaders/ThreeD.hlsli#L20)
  dithers coverage. Meadow's luminous globes return opaque color.
  [Pier 07](../../Examples/Engine.Quay/README.md#how-the-light-works) has
  custom blended glass. Start with a shared sorted premultiplied pass
  against read-only opaque depth using the same light grid. Include
  transparent depths even where opaque depth is absent. Test glass over
  glass, crossing angles and a lamp seen through a pane. Document sorting
  failures. Consider [weighted blended transparency](https://jcgt.org/published/0002/02/09/)
  for layered smoke later. It approximates ordering and cannot solve
  physical refraction. Give masked geometry an explicit ray policy too.
  [Sponza's masked groups](../../Examples/Engine.Meadow/tools/SponzaCook.cpp#L149)
  are currently [skipped by the ray scene](../../Packages/NGIN.Renderer.Terrain/src/Radiance.cpp#L88).

**Review shots.** Close the door and check light leaking through the seam.
Switch off the sign and measure both the glass highlight and nearby wall
until they settle. Confirm the eye can read black rubber beside polished
metal without ambient lift. Move one light and check whether an unrelated
shadow starts flickering. Profile shadows, opaque, transparency, GI and
bloom separately. Save and reopen the same setup through native and MCP
commands. Keep Radiance Cascades deferred.

## What stays open

- **World quality.** Revisit grass handoffs, crown silhouettes and ridge
  repetition at held-out locations with the new lighting. The [existing
  terrain budget](ngin-engine-forest.md#m85-alder-basin-at-walking-height)
  chooses scan mips at load. Track texture pressure and LOD changes during
  a reversal before committing to demand-driven mip streaming.
- **Release qualification.** Preserve the [open Windows checks](ngin-engine-forest.md#m5-windows-review-candidate)
  for Vulkan pacing, editor memory growth under validation, a reduced-budget
  soak and AMD, Intel and constrained hardware. This review used one RTX
  4080. It did not repeat those tests.
- **Disk usage.** Keep traces and approved media. Write temporary raw
  capture sequences under the system temporary directory, estimate their
  size before starting, and remove only that run's intermediates after
  verifying the encode. Old frame and depth dumps can exceed the size of
  all active players combined.

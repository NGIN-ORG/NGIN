# M9.0 · Directed world authoring

30 December 2026 · **Ready for design review** · [Milestones](../ngin-engine-forest.md#m9-directed-world-authoring) · [Journal](../../journal/m90.md)

**Start with a bend, a maple and an oak.** Move a road across four
tiles. Preserve the landmarks, restore vegetation on the old route and
explain a missing fern on the new one. The final M9 test is a second
landscape the size of Alder Basin, made from a blank recipe without
editing C++.

[![A road through the protected maple in the interaction study](../../journal/m90/conflict.png)](landscape-study.html)

**Try the [interactive study](landscape-study.html)** in a local browser.
If viewing source on GitHub, open the file from a checkout. Move the
diamond past the maple to +9 m. Choose **Why here?** and toggle
**Before**. Then undo an applied edit and try keeping the birch.
The [walkthrough](editor.md#a-two-minute-review) includes all five steps.
The illustration tests an interaction. It does not open a scene or
modify the native editor.

## What needs a decision

| Question | Recommendation | Cost or risk |
| --- | --- | --- |
| Where does an artist start? | Open the existing Landscape workspace. Draw with presets and inspect rules at a selected point. | Graph authors and preset users need the same parameter and diagnostic model. |
| What gets saved? | Keep editable decisions in one scene and reference shared sources by revision. Give a retained plant its own persistent identity. | Requires an explicit migration review before adding persisted behaviour. Undo memory must stay bounded. |
| What gets rebuilt? | Scope local operations by their dependencies. Track connected water separately. Certify the result against a full evaluation. | Each operation must declare the area it reads and can affect. Some changes require the full domain. |
| What ships? | Start with validated baked pages and an optional reader. Keep live generation a separate capability. | Extra storage and a cook step. Measure a sector before committing to a world format. |
| What should M9.1 prove? | Test reproducibility, signed coordinates and one owner per site in memory. | The first implementation milestone has limited visible UI. It reduces the chance of losing authored changes later. |

## Review material

- [Comparative findings](research.md) link the eight tool studies and
  three papers to decisions about placement, routing and water.
- [Existing implementation](current-world.md) traces the scene, current
  limits, streaming, cooking, player and MCP behaviour at `ff6ad7e`.
- [Architecture](architecture.md) covers versioning, identity, generation
  order, stale work, publishing, runtime independence and future game saves.
- [Editor designs](editor.md) cover perspective and plan, docking,
  gesture conflicts, the graph, missing vegetation and command parity.
- [Acceptance and performance plan](../measurements/m90-review.md) gives
  the exact trial, a calculated rebuild boundary, proposed latency targets
  and evidence required at each milestone.

## Boundary for the next review

If approved, **M9.1** begins with a read-only v1 adapter and an in-memory
test recipe. Change a synthetic road footprint, force two sites with the
same seed, move an authored tree across zero and undo the change while a
job is running. Compare canonical results under different worker counts.
Stop if a duplicate appears, an override changes target or a distant
cell changes unexpectedly.

This review leaves the engine, file formats, command registry, renderer
defaults and third-party dependencies unchanged. Native tools, migrations,
the world cooker and the showcase are future milestones.

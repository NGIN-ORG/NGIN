# M10.0 · Effects authoring

**Design record, 30 December 2026.** This is the original proposal.
For the M10.9 implementation use the [native workspace](../../guides/ngin-effects-studio.md),
[portable effects guide](../../guides/ngin-effects.md) and
[playable clips](../../../Examples/Engine.EffectsLab/README.md). The
[journal](../../journal/m10.md) and [Windows measurements](../measurements/m10-review.md)
record what we tried, kept and deferred.

[![An isolated arc weld with the Spatter stack and three emitter lanes](../../journal/m100/weld.png)](effects-study.html)

## Try the design

Open the [interactive study](effects-study.html) locally. In PowerShell
from the repository root, run

```powershell
Start-Process -FilePath (Resolve-Path .\docs\plans\m10\effects-study.html).Path
```

1. In **Arc weld**, select **Spatter → Budget** and reduce capacity to
   **52**. Inspect the red marks and press **Fit peak demand**, then undo.
2. In **Spillway**, drag the opacity peak in **Graph**. Return to **Stack**
   and compare with **Original** at the same tick.
3. Switch back to **Arc weld**. The first playhead, history and budget
   remain independent. That is the first proposed SDK test.

The [walkthrough](editor.md) explains the model and controls. The previews
are interactive illustrations. Native measurements appear separately in
the [Windows replay audit](evidence.md).

## Decisions for review

| Recommendation | Why it matters | Main cost |
| --- | --- | --- |
| Make a timeline lane select one emitter. Expose a typed graph only for a derived value. | An artist can change wind in one place and still trace what drives opacity. | The compiler and inspector must preserve source identity across both views. |
| Build the full workspace and a compact alternative as clients of the public SDK. Give agents the same semantic commands and history. | A third party can replace the tool. A job or draft cannot mutate the wrong file. | First extend single-document routing, leases and preview lifetime generically. |
| Keep a seeded CPU reference. Accelerate selected work and allow independent 2D and 3D outputs. | Headless tests, lower-end hardware and exact schedule comparisons have a control. | Providers need an explicit capability matrix, fallback reasons and parity tests. |
| Give the game ownership of hits and footsteps. Let particles react. | Disabling every effect must leave the same authoritative replay. | Collision and child effects need bounded, one-way event handling. |
| Start with sorted sprites and test smoke crossing glass before committing to a transparency technique. | Stable motion, legible dark scenes and thin edges matter more than a synthetic count. | Some effects need separate depth treatment. More advanced blending needs a Graphics decision. |
| Test a flipbook, density injection and baked volume before funding live smoke simulation. | A close orbit or moving obstacle must demonstrate the added value. | Interactive fluid simulation remains a later option. |

## Proposed sequence after review

Each row ends in a demonstration. The new source format, any pack or
scene changes, public SDK changes and third-party dependencies remain
separate decisions. No vendor library or tool is required for this study.

| Milestone | Work | Evidence needed to move on |
| --- | --- | --- |
| M10.1 | Generic document targeting, draft leases, histories and preview ownership | Two documents and two clients. Edit one while the other plays. Reject a stale cook after close and reopen. Repeat with a non-effects tool. Freeze the host for the next plugin test. |
| M10.2 | Effect documents, typed parameters, ordered modules, curves and offline compiler | Resolve stable IDs and dependencies. Cook twice to identical bytes. Reject invalid units, cycles and unbounded work. Keep Embers v1 working. |
| M10.3 | CPU simulation, fixed-tick events, checkpoints and optional World adapter | Replay the same seeds and footstep dust with and without effects. Seek, saturate, recover and compare at matched ticks. Run without editor or graphics. |
| M10.4 | Replaceable timeline, stack, curve, graph and diagnostics tools | Recreate the two interaction studies with native controls. Edit one effect with an independent inspector and an agent. Compare diffs and undo. Demonstrate docking, keyboard workflows and recovery. |
| M10.5 | Composable sprite, streak, mesh and ribbon outputs, 2D and 3D preview | Start with one 2D spark and a 3D weld. Use the same cooked inputs in a standalone player. Inspect motion, cut, clipping, HDR and two simultaneous views. |
| M10.6 | Optional compute simulation, compaction, indirect draws and scale controls | Compare CPU, analytic and compute paths under equal coverage. Measure the crossover for many small emitters and one large pool. Force a missing capability and exercise fallback. |
| M10.7 | Wind, terrain and collision inputs, bounded events and reusable subeffects | Follow seeds across a streamed boundary, replay simultaneous impacts and hit a thin plate at speed. Use the same event tape after removing the effects package. |
| M10.8 | Waterfall mist, lit smoke, glass, mixed resolution and volume experiments | Compare a moving pole and spray, a plume on both sides of a pane and an orbit around a burst. Reject trails, layering errors and excessive cost. Keep cheaper variants. |
| M10.9 | Independent tool delivery, polished playable scenes and Windows performance review | Stage external tools against the frozen host. Ship the seed, dust and waterfall routes plus a dark weld showcase for review. Record motion, paired timing, memory, fallbacks and disabled replay. |

## Read by question

- [What did six authoring tools and the rendering literature teach us?](research.md)
- [What does NGIN do today and what did we measure?](evidence.md)
- [How would a game, an editor vendor and two cameras share an effect?](architecture.md)
- [What would an agent, provider, cooker and player exchange?](interfaces.md)
- [How much can we spend and what would make us reject a technique?](validation.md)
- [What did we try and change during this study?](../../journal/m100.md)

Return to the [engine roadmap](../ngin-engine-forest.md#m10-effects-authoring).

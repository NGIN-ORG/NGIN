# M9.0 · What should a road edit change?

30 December 2026 · [Roadmap](../ngin-engine-forest.md) · [Journal](../../journal/m90.md)

**Let the artist draw the bend, inspect what it affects, and keep the result
as an editable decision.** A road, its exposed soil, a planting exclusion
and a row of ferns should agree on where the road is. An artist who keeps
one tree should still be able to regenerate the rest of the landscape.

We compared documented workflows against the same four-tile exercise.
This is a design study using first-party documentation and research
papers. We have no comparative task times, user-study results or
benchmarks of the commercial products. The choices below are proposals.

## What we would borrow

| Workflow | First-party evidence | Consequence for our design |
| --- | --- | --- |
| Draw a path with a reusable preset | [Unreal PCG editor mode](https://dev.epicgames.com/documentation/en-us/unreal-engine/pcg-editor-mode-in-unreal-engine) | Start in the viewport. The preset owns the rules, the scene owns the curve. Inspect the graph only when needed. |
| Combine slope, height and aspect | [Houdini feature masks](https://www.sidefx.com/docs/houdini/nodes/sop/heightfield_maskbyfeature.html) | Show which rules apply, including inherited rules. A new empty zone affects nothing. Removing the last filter from a defined zone previews its full extent. |
| Work on a small region of a large build | [Gaea tile seams](https://docs.gaea.app/guides/scenarios/large-projects/resolution-tiles-without-seams.html) | Preserve the full world's units, origins and range. Show the area read separately from the cells that change. |
| Reuse one shape for terrain and coverage | [World Machine Shapes](https://help.world-machine.com/topic/device-layoutgeneratordevice/) | A single route drives grade, surface, shoulders, planting and collision inputs. Keep the curve and distances in metres. |
| Combine reusable spawners | [Gaia Pro 2021 mask inheritance](https://canopy.procedural-worlds.com/library/tools/gaia-pro-2021/written-articles/populating_your_world/3-introduction-to-masks-r50/) | A bare patch needs an explanation. Show the decisive rejection first and offer the preceding values on demand. |
| Protect a region during regeneration | [MapMagic locks](https://gitlab.com/denispahunov/mapmagic/-/wikis/Main/Locks) | Distinguish an individual landmark from a protected terrain pad. One world position determines a root's elevation across seams. |
| Edit a generator or one individual | [SpeedTree randomization](https://docs.unity.com/en-us/speedtree-modeler/10/randomization) | Show the scope before editing. Save a kept instance independently of its source so that it survives replacement of the generator. |
| Author plant variants externally | [ProcThreeTree / TreeGen Studio](https://github.com/SamG-Coder/ProcThreeTree) | Test mesh, wind and level-of-detail imports separately. The placement recipe refers to approved asset identities. No DCC application is required to open a cooked world. |

The [terrain comparison](terrain-research.md) and [ecology comparison](ecology-research.md)
document the tradeoffs, source versions where relevant and an exercise
that could expose a failure for each approach.

## Three decisions that change the implementation

### Suggest routes after hand editing works

Galin and colleagues search for a route with direction-dependent costs
for slope and natural obstacles, then adapt the surrounding terrain.
[Procedural Generation of Roads](https://perso.liris.cnrs.fr/egalin/Articles/2010-roads.pdf).

First make an artist's explicit curve authoritative. Compute grade on
the proposed profile, display the worst interval, and reject impossible
crossings. Later, compare suggested alternatives only between fixed
anchors. Cost can favour shallow slopes, short routes and existing
clearings. Protected footprints and disallowed crossings are hard
constraints. Keep the chosen control points. A change to a routing
heuristic must never silently move a saved bend. A solver that finds no
legal path should identify the conflicting constraint.

### Treat drainage as a connected system

Génevaux and colleagues construct and analyse a drainage network before
combining river and terrain patches. [Terrain Generation Using Procedural
Models Based on Hydrology](https://perso.liris.cnrs.fr/eric.galin/Articles/2013-river-networks.pdf).

For M9.5, store outlets and connected reaches. Route over the terrain
before road grading, freeze that result for the current evaluation,
then verify the terrain after cuts and fills. A road that dams a stream
requires a crossing decision or a revised watercourse. Reject circular
dependencies. A material change stays local. Moving an outlet can require
revisiting the connected catchment and both old and new downstream paths.
Do not charge a fern paint stroke for a watershed calculation.

### Give a forest structure at more than one scale

Lane and Prusinkiewicz distinguish inferring placements from density
from simulating interactions between individuals. They also distinguish
the distribution of plants from their detailed geometry.
[Generating Spatial Distributions for Multilevel Models of Plant Communities](https://www.algorithmicbotany.org/papers/eco.gi2002.html).

Start with authored stands, gaps and an age mix. Within a stand, use
moisture and exposure to vary species and density, then a short-range
spacing rule to thin candidates. Old trees can influence fern cover
and deadwood without running decades of simulation. Ask an artist to
preserve a sightline from the trail while increasing density on the
opposite slope. A fixed whole-world population or an order-dependent
growth simulation could move distant trees to compensate. Keep both
out of the initial local preset.

## How to challenge the recommendation

Give two creators the same scene. One uses the viewport, one a command
client. Ask each to pin the oak, move the bend, explain one missing
fern, and restore the old route. Record completion, mistaken edits,
whether the graph was needed, and both saved results. Then have a
third person reopen the project and reproduce the cook with a different
worker count. A quicker interaction that silently changes distant
plants fails this exercise. These trials await working tools.

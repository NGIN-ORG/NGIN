# M9.0 · What happens to the forest when a road moves?

**Recommendation.** Keep the road editable, derive its planting restrictions
from the same curve as its surface, and let an artist protect a single tree
without freezing the surrounding woodland. Make the reason for an empty
patch as easy to inspect as the reason for a visible tree.

This is a review of first-party documentation. We did not run the products,
compare their speed or evaluate asset licenses. The five examples below
apply their documented workflows to one proposed NGIN exercise. They imply
no tool dependency or new scene format.

## The test site

Start at the junction of four 32 m tiles in [Alder Basin's existing corner
test](../../../Examples/Engine.Meadow/tests/Edits.cpp). A planted maple at
the origin belongs to one tile and its crown affects neighbouring cells.
The [editor test](../../../Tools/NGIN.Editor/tests/Basin.py) places a maple
25 cm inside a corner, undoes the edits, reapplies them and saves. These
are useful controls because the [scene format](../../guides/ngin-scene.md#optional-landscape-edits-and-camera)
already supports maple, birch and spruce. Separately, the [authored
oak](../../../Examples/Engine.Meadow/content/kit/basin.scene.json) is a
mesh hierarchy. Test its protection as a landmark without adding a species.

Now imagine a gravel lane skirting the maple, a wet ditch on one side,
and a meadow opening onto a view of the valley. Move the bend across
the corner. Which things should follow it, which should stay put, and
how can an artist tell before applying the edit?

## World Machine · One drawing can have several uses

The Shapes device lets an artist draw paths and polygons, blend them
into the terrain and output a separate binary mask. The Professional
guide describes a limit of tiled simulation. For erosion, missing
context beyond the tile can change the result. World Machine computes
extra area and blends the overlap. [Shapes](https://help.world-machine.com/topic/device-layoutgeneratordevice/),
[Tiled output and potential issues](https://help.world-machine.com/topic/world-machine-professional-edition-addendum/).

**Design implication.** Keep the original curve and measure distance
from its centreline in metres. A binary footprint alone loses the distance
needed for a soft verge. Use that distance to clear the carriageway, taper
the shoulder and scatter gravel. Let the ditch follow one side of the
curve while the meadow stays fixed in world coordinates. When a bend
moves, clear its old footprint as well as populating the new one.

**Failure to test.** A visually seamless join can still drain toward
the wrong catchment. Show a wider rebuild when drainage depends on
upstream terrain. Compare flow destinations and crossing heights with
a clean cook. Matching colours at the tile edge is insufficient.

## Gaia · Explain inherited placement rules

In the Gaia Pro 2021 guides, a biome groups spawners for reuse. Masks at
the biome, spawner and individual rule levels all influence placement.
The guide describes how an inherited mask can affect a preview even when
both local lists are empty. [Biome Controller](https://canopy.procedural-worlds.com/library/tools/gaia-pro-2021/written-articles/populating_your_world/1a-introduction-to-the-biome-controller-r52/),
[Connected mask lists](https://canopy.procedural-worlds.com/library/tools/gaia-pro-2021/written-articles/populating_your_world/3-introduction-to-masks-r50/).

**Design implication.** A reusable wet verge preset saves repeated
work. Its cost is that a missing plant may depend on a rule far from
the selected control. Let an artist click bare ground, choose **Why
here?** and inspect one candidate's ordered decisions. The following
values are illustrative, with a multiply operation at each soft mask.

| Source | Input | Running suitability |
| --- | ---: | ---: |
| Wet verge zone | 0.80 | 0.80 |
| Understory slope mask | 0.75 | 0.60 |
| Fern moisture preference | 0.50 | 0.30 |
| Road surface exclusion | Inside | Rejected |

Show **Road surface excludes ferns** first. Expanding it reveals the
table and links to the bend and masks. After rerouting the lane, a score
of 0.30 alone does not guarantee a fern. Show the candidate's actual
selection and spacing decisions too. A point with no generated candidate
should say so. Return the same evidence through editor commands for
agent use, computed on demand for the selected revision.

## MapMagic 2 · Keep terrain protection precise

MapMagic supports draft and full terrain generation with independent
edge margins. Its lock tutorial preserves hand-shaped terrain inside
a radius and blends it into its surroundings. The tutorial explicitly
warns that a lock following relative height cannot span a tile seam
because the tiles can disagree on its elevation. [Tile settings](https://gitlab.com/denispahunov/mapmagic/-/wikis/Main/Settings),
[Locks tutorial](https://gitlab.com/denispahunov/mapmagic/-/wikis/Main/Locks).

**Design implication.** Give the protected maple one world position
and one owner. For a tree attached to ground, preserve its horizontal
position and evaluate its root height from the same final terrain
triangles as the player. A planted tree should still allow grass and
drainage to change nearby. Reserve area protection for a larger authored
feature such as a level building pad. Show its protected interior and
transition width separately. Keep the outline visible even when the draft
grid is too coarse to show the change.

**Failure to test.** Approach the corner from each quadrant with a
different tile loaded first. The tree should have one identity, the same
height and a continuous crown across the seam. Previewing a road through
its trunk must identify the conflict and offer to reroute or move the
tree explicitly. Discarding the preview should leave the tree untouched.

## SpeedTree Modeler · Protect the individual from a rule change

SpeedTree distinguishes edits to a generator from edits to an individual
part of the tree. Randomizing a generator or one of its ancestors can
remove a component and lose its local edits. [Editing modes](https://docs.unity.com/en-us/speedtree-modeler/10/editing-modes),
[Randomization](https://docs.unity.com/en-us/speedtree-modeler/10/randomization).

**Design implication.** Apply this distinction at stand scale. Give
**Edit habitat** and **Keep this tree** different, visible scopes.
Keeping a tree should record its chosen appearance and position as an
authored placement and suppress the original generated candidate in the
same undo step. Keep the source identity for inspection. Avoid relying
on its array index or on the nearest surviving stem.

**Failure to test.** Reseed the surrounding forest, then remove the
generator. The kept tree survives. An exclusion or adjustment referring
to a vanished candidate appears in the change preview for explicit
resolution. Silently transferring an artist's edit to a different
tree would be a data loss bug.

## ProcThreeTree · Separate plant design from placement

The suggested ProcThreeTree project now presents itself as TreeGen
Studio. Its editable plant recipes cover age, branch shape and materials.
The project lists mesh exports and levels of detail. [TreeGen Studio
project and export options](https://github.com/SamG-Coder/ProcThreeTree).

**Design implication.** Treat a young, mature and storm-damaged maple as
a small set of approved assets. Use habitat conditions to choose among
them, group similar ages in stands and leave a few older survivors.
This keeps an artist's silhouette choices repeatable while limiting
the number of unique meshes. Keep plant recipes with source assets
and use persistent asset IDs in the [cooked pack](../../guides/ngin-assets.md).

**Future evaluation.** Trial one export through the existing asset
workflow. Check scale, root pivot, alpha coverage, wind data, collision,
LOD transitions and redistribution terms before proposing adoption.
Replacing a crown mesh should preserve the tree's identity. If the
replacement changes its footprint, preview affected neighbours and
their clearance conflicts.

## What belongs in the first review

1. **Move one bend.** Show the old and new footprints, a protected tree
   conflict and the cells that need work. Reject an invalid edit without
   touching saved data. Make a valid edit one undo step.
2. **Inspect an empty verge.** Show which rule removed a candidate and
   what the same point would produce after the edit. The viewport and a
   headless command must agree at the same revision.
3. **Prove locality.** Compare complete and incremental cooks with
   different worker counts. Check the four shared edges, tree identity,
   restored old verge and unchanged distant cells. Measure an ordinary
   bend separately from a change that reroutes water.

The [M8.7 measurements](../../journal/m87.md) already separate worker
time, presentation and command latency. Retain that split for these
tests so a fast draft cannot conceal a slow or incorrect final cook.

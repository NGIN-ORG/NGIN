# M9.0 · One bend, three terrain workflows

[Directed world authoring](../ngin-authoring.md#directed-procedural-worlds) ·
[Alder Basin editing baseline](../../journal/m87.md)

**Question.** An artist steers a woodland track around a favourite maple.
What should change on each side of a tile boundary, and how can the artist
tell why?

This is a review of first-party documentation. The Alder Basin examples
are proposed exercises. We did not run the commercial tools or measure
their speed. The tradeoffs and NGIN recommendations are our interpretation.

Use the existing [editor test](../../../Tools/NGIN.Editor/tests/Basin.py)
as a common starting point. Maple 9821 stands at XZ (0.25, 0.25) metres,
near the intersection of four tiles. The [terrain test](../../../Examples/Engine.Meadow/tests/Edits.cpp)
also checks a tree exactly on that corner. For M9, keep the maple, move
the bend, clear the new tread and let the old verge grow back. Both tree
positions matter. A near miss tests protection. An exact tie tests ownership.

## Unreal Engine PCG · Sketch first, inspect the result

Epic's experimental PCG editor mode associates viewport presets with
graphs and parameters. Artists can paint or draw splines. A graph author
can inspect point attributes at intermediate nodes. [PCG editor mode](https://dev.epicgames.com/documentation/en-us/unreal-engine/pcg-editor-mode-in-unreal-engine)
and [graph inspection](https://dev.epicgames.com/documentation/en-us/unreal-engine/procedural-content-generation-overview-for-unreal-engine).

Unreal's Landscape splines show the track width and falloff separately.
PCG can sample a curve or its surrounding volume. [Landscape splines](https://dev.epicgames.com/documentation/en-us/unreal-engine/landscape-splines-in-unreal-engine)
and [PCG spline sampler](https://dev.epicgames.com/documentation/en-us/unreal-engine/procedural-content-generation-framework-node-reference-in-unreal-engine).

**Creator tradeoff.** A designer can work directly on the route while
a specialist tunes the generator. But a graph that passes coarse points
to fine cells can duplicate those points. Epic describes bounds culling
as a remedy. [PCG generation modes](https://dev.epicgames.com/documentation/en-us/unreal-engine/using-pcg-generation-modes-in-unreal-engine).
Requiring each preset author to remember that step would make a missing
filter look like unusually dense planting along a boundary.

**Alder Basin exercise.** Show the tread and the outer influence of the
bend while dragging it. Sample roadside plants from the route. Let all
four cells read the maple's clearance, but assign one cell responsibility
for emitting it. Selecting a plant should lead back to its source rule.
Reserve the cell grid and the list of affected neighbours for inspection.
Changing preview detail must never change which cell owns a tree.

## Houdini · Explain why the verge is bare

SideFX's feature masks intersect enabled criteria such as slope, elevation
and aspect. Turning every criterion off selects the entire field. Geometry
can define a separate mask, and the operator combining two masks defaults
to replacement. [HeightField Mask by Feature](https://www.sidefx.com/docs/houdini/nodes/sop/heightfield_maskbyfeature.html)
and [terrain masking](https://www.sidefx.com/docs/houdini/heightfields/masking.html).

Scatter can target density, coverage, a fixed count or the surroundings
of tagged points. Erosion can also supply reusable sediment and flow
layers. [HeightField Scatter](https://www.sidefx.com/docs/houdini/nodes/sop/heightfield_scatter.html)
and [terrain layers](https://www.sidefx.com/docs/houdini/heightfields/texturelayers.html).

**Creator tradeoff.** Independent masks can explain an empty verge.
A final distribution alone cannot distinguish a failed slope test from a
painted patch being replaced. A fixed population across an entire zone
also couples remote parts of it. Removing habitat in one corner may
force new placements elsewhere to maintain the total.

**Alder Basin exercise.** Paint a fern patch beside the track. Limit it
to sheltered slopes, then move the bend through the patch. Inspect both
a surviving fern and an empty spot. A useful answer for the latter is
“The slope passes. The road shoulder excludes plants within 1 m.
This point is 0.6 m away.” These values illustrate the interaction.
Show the named inputs, their combination and the decisive exclusion.
Preserve the painted layer when the road moves. Default to density per
area for local edits. Require explicit scope for exact population counts.
Preview the extent of an unrestricted rule before applying it.

## Gaea · Keep a close preview faithful to its surroundings

QuadSpinner supports detailed previews of selected regions after baking
required upstream generators. Hybrid builds can process a larger area
and divide it into smaller output tiles. [Regions](https://docs.gaea.app/using/using-gaea/build-and-export/regions/index.html)
and [tiled builds](https://docs.gaea.app/using/using-gaea/build-and-export/tiled-builds.html).

**Creator tradeoff.** The artist can inspect one bend at full detail,
but a change to the larger landform can make the region's inputs stale.
Blending the border cannot repair different height ranges normalized
independently in adjacent tiles. QuadSpinner recommends checking neighbouring
tiles in the destination tool before a whole-world build. [Tile seam guide](https://docs.gaea.app/guides/scenarios/large-projects/resolution-tiles-without-seams.html).

**Alder Basin exercise.** Preview the four tiles around the bend using
the same height range and world coordinates as the full cook. Allow a
filter to read outside the preview. Distinguish the area read from the
area rewritten. If a changed channel redirects drainage beyond the bend,
show which larger calculation must run and keep the last valid terrain
visible with its revision marked stale. Compare shared heights, masks
and plant IDs against the same area cropped from a full cook.

## What to prove first

| Deliberate change | Proposed check |
| --- | --- |
| Move the bend across the corner, then undo | The old tread recovers. The maple keeps its identity. Undo restores every affected tile's original content. |
| Disable the last habitat constraint | The preview identifies the expanded area before commit. The protected tree and road exclusions still apply. |
| Change cook order or work in a smaller region | Corresponding cells agree with a clean whole-world cook. No duplicated stems or discontinuities appear at the corner. |
| Reopen the scene in a fresh player | The road and planting match the approved preview. A successful save alone missed this failure in [M8.7](../../journal/m87.md#one-hill-two-applications). |

These are checks for future implementation. The current [scene contract](../../guides/ngin-scene.md#optional-landscape-edits-and-camera)
supports disk strokes and explicit trees. It does not encode this road
or the proposed habitat rules.

# From a grove to two games

**Retrospective reconstructed from the December 27–28, 2026 repository
history.** M0 through M4 overlap in the original implementation. The chapter
boundaries follow the [engineering plan](../plans/ngin-engine-foundations.md).
Short revisions identify the recorded evidence or image introduction. Where
we lack the capture binary, the image documents appearance only.

## M0 Measuring the grove

An early player could switch between forest and voxel representations.
Comparing speeds meant first checking what the application really presented.
We corrected D3D12 presentation and readback and enforced the requested
benchmark extent in `6e625da`. We separated acquisition, recording, submission
and presentation time. At 1280 × 720 the visibility check covered 1,909 forest
clusters and 934 voxel clusters. A successful Present call cannot tell us when
a person saw the image. [Windows baseline at 1d4e4a6](../plans/measurements/briar-win-4080.md).

![Early Briar grove](../../Examples/Engine.Forest/docs/briar.jpg)

*Figure 1. The early grove introduced in 89cef70, before the Windows resolution
sweep. It gives the visual starting point for the later trail.*

## M1 One scene, three consumers

We wanted to change an object once and see the same saved result in the
editor, a standalone player and a simulation with no graphics. We split
authored IDs from live ECS handles, cooked the assets independently and
replayed 600 ticks in a windowless host (`58be4ae`). Two selectable players
then consumed the same source assets (`4431fb3`). Guarded saves and isolated
play let us stop a simulation without losing the edit camera. The lasting
design decision was to put transactions in a [windowless session](../guides/ngin-editor-commands.md).
That separation becomes useful again in M5.1.

![First native scene editor](../../Tools/NGIN.Editor/docs/viewport.png)

*Figure 2. Native scene editing at 08a12ac. The scene and its editable
transform are visible together. The replay is a separate CPU test.*

## M2 Programming the frame

The second renderer had to earn its independence. We composed cooked sprites
and meshes into separate views, then inspected pass dependencies and resource
lifetimes (`ca76f64`, `add1d52`). Transparent sprites forced us to preserve
painter order even when regrouping by material would reduce draw calls.
[Mixed scene and replay instructions](../../Examples/Engine.Mixed/README.md).

![Island in the mixed scene](../../Examples/Engine.Mixed/island.png)

*Figure 3. Shared content in the mixed sample at add1d52. Compare with
the diagnostic view in Figure 4.*

## M3 Visibility

We tried counted indexed draws, native mesh dispatch and a conservative
hierarchical depth test. The depth test rejected 105 forest groups and 152
voxel groups with zero differing pixels at 960 × 540. Yet at 1440p the
additional passes cost more than they saved. We kept occlusion optional.
The useful measurement was total frame time alongside correctness.
[Visibility decisions and counters](../plans/measurements/m4-review.md#decisions-for-the-reference-profile).

![Mixed scene overdraw diagnostic](../../Examples/Engine.Mixed/overdraw.png)

*Figure 4. Overdraw inspection at 233c626. This visualizes cost in the mixed
scene. The rejection counts came from separate forest and voxel runs.*

## M4 A playable forest

The challenge shifted from rendering a view to finishing a route. We added
a brook, bridge collisions and a bell crossing, then streamed the surrounding
forest with bounded pages. Alongside it, Mosslight used a sprite atlas,
fixed-step movement and its own light pass. Its deterministic completion test
exercised the same toolkit from a different game. Native docking and
persistent windows made it possible to give each project its own workspace.
[Development review and checks](../plans/measurements/m4-review.md).

![Bell Crossing](../../Examples/Engine.Forest/docs/bellwater.jpg)

*Figure 5. The crossing at 4cf9c9a, with dual shadows and bloom.*

![Mosslight](../../Examples/Engine.Woodland/docs/mosslight.png)

*Figure 6. Mosslight at f5c6fb7. A useful live demonstration is to switch
projects and show which graphics dependencies each player actually loads.*

## M4.5 Beyond the trail

The trail looked more intentional than much of the surrounding forest. During
review, nearby changes in detail were distracting. We added off-route views
and compared cold loads at terrain-relative positions. The route now included
different ground cover, silhouettes and lighting at Copper Hollow, Kingfisher
Bend and Birchwood. A repeatable still could reveal a hole but could miss a
pop during movement. The next comparison needed a longer horizon.
[Routes, settings and measurements](../plans/measurements/m45-review.md).

![Copper Hollow](../../Examples/Engine.Forest/docs/copper-hollow.jpg)

*Figure 7. Copper Hollow from 86ac8e7. Look at the variation below the canopy.*

## M4.6 Keeping the horizon

We compared the old 72 m far plane with a 176 m horizon, moved the fine
vegetation transition from 16–28 m to 23–41 m and introduced overlapping
streaming grids. We tried forward and deferred lighting under matched coverage,
streamed sky and bounce probes and tested grass against sloped ground. The
wilderness survey found 53,040 trees across 4,080 cells. Only part of that
population was resident at once. [Survey and comparisons](../plans/measurements/m46-review.md#continuity-and-cost).

![Birchwood forest](../../Examples/Engine.Forest/docs/birchwood-46.jpg)

*Figure 8. Birchwood at 8ca4d20. Compare the layered crowns with Figure 1.
The locations differ, so this is a visual history rather than a controlled A/B.*

![Live landscape editing](../../Tools/NGIN.Editor/docs/landscape-46.png)

*Figure 9. Landscape tools at 8ca4d20. The edit can be reviewed in its
rendered context.*

## M5 Five pixels

A useful talk opening is a forest frame that looks unchanged. Ask the audience
to find the difference before showing the overlay.

![D3D12 vista difference view with five changed pixels](m5-difference.png)

*Figure 10. Archived M5 viewer capture. Vista, D3D12, 1280 × 720, frame 14,
five RGB8 pixels changed and peak difference 19. The image came from the
development comparison. Its exact build is unknown.*

The initial D3D12 holdout failed four of 30 comparisons. Ordering visible
geometry on the GPU (`0658419`) made all 30 comparisons match on each API.
The 90-second tour also exposed a 563.51 ms camera cut. Preparing its
destination at load reduced that exploratory measurement to 6.53 ms, at the
cost of longer startup and a reservation of 321,323,976 device bytes when
budget permitted. An unannounced teleport still needs its own test.

The packaged player produced 100,000 steady samples on one Windows RTX 4080.
Four Vulkan steady intervals exceeded 33.3 ms despite the passing percentiles.
Extra D3D12 validation also exposed unresolved editor memory growth. These
are reasons to preserve the slow frames and instrumentation details with the
headline numbers. [M5 procedure, machine and limitations](../plans/measurements/m5-review.md)
and [raw-series hashes and summaries](../plans/measurements/m5-win-4080.json).

**Next question.** Can a person and an AI tool share the same live document
and undo history without either silently overwriting the other's work?

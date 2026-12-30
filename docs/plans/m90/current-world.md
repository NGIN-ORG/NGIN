# M9.0 · What Alder Basin can author today

[Roadmap](../ngin-engine-forest.md) · [Existing editing workflow](../../guides/ngin-editor-workspace.md#explore-alder-basin) · [M8.7 measurements](../../journal/m87.md#how-long-did-the-edit-take)

**Baseline at `ff6ad7e`.** The editor can already raise ground across a
four-tile corner, plant a tree, undo, save and replay those edits in
the player. Try moving the bend in the existing trail. Its route, worn
surface and influence on the forest come from C++ functions. The scene
contains no control points to move.

This audit follows the authored inputs through the code and existing tests.
The cell enumeration below is a new calculation. The timing figures come
from M8.7. No engine build or fresh GPU benchmark was needed for this review.

## Which world is open?

| Selection | What it loads |
| --- | --- |
| Native editor `-Scene Basin` | [Alder Basin](../../../Examples/Engine.Meadow/content/kit/basin.scene.json) with the Meadow preview. The [provider](../../../Examples/Engine.Meadow/preview/Preview.cpp#L359) and [host](../../../Tools/NGIN.Editor/src/ScenePreview.cpp#L85) use the root annotation `"meadowBasin": true` to select the streamed landscape. Renaming a file should leave that annotation intact. |
| Player `--world reach --scene <saved-copy>` | Full Basin with the saved landscape and scene objects. [Argument parsing](../../../Examples/Engine.Meadow/src/Player.cpp#L411) enables authored content when the caller supplies the scene. The [player](../../../Examples/Engine.Meadow/src/Player.cpp#L1636) applies the edits separately from the ECS snapshot. A plain `--world reach` run skips this step. |
| Player `--world sector` or `--world stress` | Sector uses one 1,024 m root. Stress uses the full extent with a fixed synthetic ten-million-stem load. [The stream](../../../Examples/Engine.Meadow/src/TileStream.cpp#L176) rejects changes to its stress population. |
| Editor `-Scene Meadow` or the default game | **Alder Reach** is the separate game with a fixed landscape. The [headless player entry](../../../Examples/Engine.Meadow/src/main.cpp#L29) runs that game's verification routine. A passing headless game test says nothing about baking a Basin world. |

## Scene data and identities

The [v1 codec](../../../Packages/NGIN.Scene/src/Document.cpp#L200) validates
the members of `landscape` strictly. At the [document root](../../../Packages/NGIN.Scene/src/Document.cpp#L375)
it preserves additional authoring data, rejects `requires` and only accepts
version 1. Preserving an annotation does not guarantee that an older player
understands it. Changes that affect playable content need explicit reader
compatibility and migration tests.

| Input | Existing semantics in [Landscape.hpp](../../../Packages/NGIN.Scene/include/NGIN/Scene/Landscape.hpp#L48) |
| --- | --- |
| Terrain | Ordered XZ disks, radius 0.05–4,096 m. Each weighted raise clamps the running height offset to ±8 m. Cover blends toward a non-neutral value in 0–2. Exclusion applies to the whole disk interior. |
| Habitat | The last non-neutral biome wins. Repeated contributions to the current biome keep its strongest weight. The available choices are natural, meadow, spruce, birch and autumn. |
| Planted trees | Unique, nonzero 64-bit placement IDs. Spruce, birch or maple at scale 0.25–2.5. Both coordinates must lie in [−512, 512) m. Each 16 × 16 m cell holds up to eight placements. |
| Time and capacity | Up to 4,096 strokes, 4,096 trees and 4,096 camera keys separately. Wind is a 0–2 multiplier. Camera ticks increase strictly at 60 Hz with a maximum tick of 5,184,000. |

The road test can use **two kinds of landmark**. The existing
[Riverside oak](../../../Examples/Engine.Meadow/content/kit/basin.scene.json#L23)
is scene mesh object 8002 at XZ (17, 3) with crown child 8003. Protect
both its hierarchy and the ground around it. A planted maple is a separate
`TreePlacement` whose height [follows the ground](../../../Examples/Engine.Meadow/src/Canopy.cpp#L84).
Keep its ID and ensure that only one tile owns it. Oak is absent from the
planting menu. Neither case exercises pinning a generated candidate.

### Why a tree seed cannot identify a tree

[Canopy sampling](../../../Examples/Engine.Meadow/src/Canopy.cpp#L66)
seeds a jittered site from the signed coordinates of a 4 m cell.
[All canopy levels](../../../Examples/Engine.Meadow/src/Canopy.cpp#L729)
use the same sites. The random sequence is independent of page order.
Yet cells (1, 1) and (−1, −1) both give `0x57953f3c` **before** the
mixing function. They must retain distinct addresses if an artist
excludes or moves just one candidate.

The full 3,072 × 5,120 m rectangle has **983,040 possible sites and
819,153 distinct inputs** to the current mixer. This counts cells before
occupancy and habitat tests. It says nothing about the number of visible
trees. Reproduce the count using unsigned 32-bit arithmetic in Python.

```python
inputs = [(i * 0x5bc80b93 ^ j * 0x79a653d1 ^ 0x75fb677e) & 0xffffffff
          for i in range(-384, 384) for j in range(-640, 640)]
print(len(inputs), len(set(inputs)))
```

Changing the old random sequence would move established trees. A durable
reference can retain the original cell, generator and candidate slot
independently of the values used to randomize its appearance.

## What happens when an artist edits the ground?

1. **The editor owns the change.** A [native drag](../../../Tools/NGIN.Editor/src/Landscape.cpp#L272)
   edits a temporary landscape and commits on release. The
   [scene commands](../../../Tools/NGIN.Editor/src/SceneCommands.cpp#L827)
   expose `scene.landscape.list`, `scene.landscape.paint`, `scene.landscape.wind`,
   `scene.tree.set` and `scene.tree.remove`. A paint request appends its disks
   immediately as one edit. Both paths use [Session::SetLandscape](../../../Packages/NGIN.Editor/src/Structure.cpp#L26),
   which validates the full value, skips identical changes and stores the
   previous landscape for undo. Large repeated edits would retain multiple
   complete versions.
2. **The stream identifies affected pages.** Each [quadtree](../../../Packages/NGIN.Renderer.Terrain/include/NGIN/Renderer/Terrain/Tile.hpp)
   spans 1,024 m down to 32 m leaves. Basin has 3 × 5 playable roots and
   a coarse horizon ring. [TileStream](../../../Examples/Engine.Meadow/src/TileStream.cpp#L203)
   compares ordered old and new strokes and trees near each active page.
   The [16 m sampling margin](../../../Examples/Engine.Meadow/src/TileStream.cpp#L30)
   covers today's neighbouring geometry. Its size happens to equal the
   planting quota cell width. Wider shoulders and connected river reaches
   need their own dependency bounds. Wind and camera changes skip geometry.
3. **Workers generate the replacement.** Workers hold immutable inputs.
   [Publication](../../../Examples/Engine.Meadow/src/TileStream.cpp#L318)
   discards stale results. A [renderer refresh](../../../Packages/NGIN.Renderer.Terrain/src/Renderer.cpp#L1278)
   resets history and [settles affected pages](../../../Packages/NGIN.Renderer.Terrain/src/TileRenderer.inl#L324).
   Even with worker threads, a large edit can block presentation.
4. **Several consumers must agree.** The [valley and trail](../../../Examples/Engine.Meadow/src/Basin.cpp#L68)
   feed height, tree probability, grass, soil and debris. The
   [edited ground query](../../../Examples/Engine.Meadow/src/Basin.cpp#L896)
   interpolates one-metre terrain triangles. `BasinWoods` samples the
   continuous valley plus the local raise. A narrow stroke between vertices
   can affect a site while missing the displayed mesh. The
   [ray scene](../../../Packages/NGIN.Renderer.Terrain/src/SurfaceCache.inl#L57) and
   [local light geometry](../../../Packages/NGIN.Renderer.Terrain/src/Clustered.inl#L140)
   also generate terrain and canopy proxies. A changed road must reach
   all these consumers, including after a save and reload.

## Automation and cooking boundaries

The [MCP adapter](../../../Tools/NGIN.Editor/docs/mcp.md) discovers the
native registry and forwards calls. The [host](../../../Tools/NGIN.Editor/src/Commands.cpp#L417)
checks grants, document, revision, request ID and preview ownership.
Requests fit in 64 KiB and responses in 1 MiB. Use the
[automation guide](../../guides/ngin-editor-automation.md) for the current
transport. The [command tests](../../../Tools/NGIN.Editor/tests/SceneCommandTests.cpp#L149)
round-trip a tree ID above 2⁵³ as a decimal string to preserve precision.
The [CLI editor protocol](../../reference/editor-protocol.md)
describes project metadata and authoring plans, a separate interface.

Two limits matter for parity. The [standalone command host](../../../Tools/NGIN.Editor/src/main.cpp#L119)
has no live preview provider. The [landscape commands](../../../Tools/NGIN.Editor/src/SceneCommands.cpp#L676)
check brush centres against provider extents only when those extents are
available. Also, [the existing preview transaction](../../../Tools/NGIN.Editor/src/SceneCommands.cpp#L781)
handles transforms and tint. Previewing a road edit through MCP would need
a matching landscape operation and a host-independent way to check bounds.

The [Meadow manifest](../../../Examples/Engine.Meadow/Engine.Meadow.nginproj#L45)
cooks kit assets to `content.ngap` and stages scenes and material binaries
alongside the pack. [The asset cooker](../../guides/ngin-assets.md#cook-in-memory)
already supports validated incremental reuse. [Basin page generation](../../../Examples/Engine.Meadow/src/TileStream.cpp#L53)
currently produces in-memory geometry on demand. A saved edit, a reusable
asset pack and a baked world are three different outputs.
[NGIN.World](../../../Packages/NGIN.World/include/NGIN/World/World.hpp#L19)
already owns ECS simulation and snapshot extraction. Keep the
[tooling and runtime separation](../../architecture/decisions/0002-tooling-runtime-separation.md)
when introducing world cooking.

## Existing evidence to carry forward

| Evidence | Coverage and remaining gap |
| --- | --- |
| [Scene tests](../../../Packages/NGIN.Scene/tests/SceneTests.cpp#L147) and [session tests](../../../Packages/NGIN.Editor/tests/SessionTests.cpp#L144) | Validation, placement limits, serialization and undo. Add migration and orphaned override cases when introducing new data. |
| [Basin edit tests](../../../Examples/Engine.Meadow/tests/Edits.cpp) | Four-way seam, canopy density across boundaries, stale jobs, undo, redo and a clean regeneration comparison. The test hashes resident vertices, indices and grass samples. It does not compare complete baked worlds or vary worker counts. |
| [Command tests](../../../Tools/NGIN.Editor/tests/SceneCommandTests.cpp#L139) and [live MCP test](../../../Tools/NGIN.Editor/tests/Basin.py#L104) | Paint, placement limits, revisions, saving, reopening and checking the player. A first road test can reuse the same corner and camera. |
| [Historical timings](../../journal/m87.md#how-long-did-the-edit-take) | A sector edit replaced 21 of 221 resident pages, CPU p95 48.67 ms. A separate live raise reached Present at p95 48.24 ms on D3D12 and 54.16 ms on Vulkan. The corresponding MCP round trips took 145.57 and 137.74 ms. These measurements cover a resident corner. A cold crossing, a long spline and a whole-world bake still need separate measurements. |

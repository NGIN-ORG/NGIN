# Before M9 · The shadow edge and the missing tree

29 December 2026 · [Priorities](../plans/pre-m9-review.md) ·
[Measurements and hashes](../plans/measurements/pre-m9-win-4080.json) ·
[Six original traces and logs](../plans/measurements/pre-m9-traces.zip)

We kept the [M8.6.3b surface cache](m863b.md) and tested two assumptions.
Would higher shadow resolution fix the visible steps at a reasonable cost?
Would a saved landscape edit appear in the streamed world?
All images below come from the existing Windows builds. This review changed
no renderer or editor behavior.

## Follow the left edge of the sunlight

| 2048² per map, current default | 4096² per map, same camera |
| --- | --- |
| [![Sponza floor at 2048](pre-m9/lit2.png)](pre-m9/lit2.png) | [![Sponza floor at 4096](pre-m9/lit4.png)](pre-m9/lit4.png) |
| [![Trail at 2048](pre-m9/trail.png)](pre-m9/trail.png) | [![Trail at 4096](pre-m9/trail4.png)](pre-m9/trail4.png) |

Open the originals at 100%. The left edge of the bright paving has small
teeth, easiest to see in the bottom half. The finer maps move that edge
and reveal thin shadows across the paving. On the trail look at the ground
beside the log and the patch of sunlight on the right boulder. The finer
map changes the size and distribution of light between leaves. The trail
stills use ambient mode and frozen wind. The live timings below use surface
GI and moving vegetation.

The steps persist in Sponza's direct view, with the globes absent and no
indirect bounce contribution. See [2048](pre-m9/atrium.png),
[4096](pre-m9/atrium4.png) and [8192](pre-m9/atrium8.png). This narrows
the investigation to direct lighting and image formation. Sponza has no
Basin temporal resolve. Its direct view still passes through the display
filter. Raising resolution changes world-space bias and filter width too.

We tracked the first crossing of luma 128 moving right across the floor.
Relative to 8192, the median crossing was **8.34 px left at 2048** and
**2.79 px left at 4096**. The 95th percentile of the absolute difference
was 11.85 and 4.18 px respectively. The 8192 map uses the same algorithm
and is only a fine-grid control. Distance from a straight line was a poor
measure of stair steps. The mean absolute residual of a separate fit to
each direct image was 1.76, 1.87 and 1.99 px in increasing resolution order.
The next test needs a known straight blocker, raw visibility, contact
distance and motion across the texel grid.

**Method.** At 1280 × 720, for each zero-based row 360–719, scan columns
300–599. Interpolate the crossing between adjacent pixels using display
luma `0.2126 R + 0.7152 G + 0.0722 B` on 8-bit RGB. Subtract the same
row of the fine-grid image. With Vulkan validation enabled the maximum
absolute horizontal difference from the corresponding D3D12 crossing
was 0.059 px or less at both tested resolutions. We disabled
`VK_LAYER_OWE_EXTMEM` for the two Vulkan processes only. The loader warned
about the explicit exclusion. These stills cannot establish motion quality.

Sponza captures use the NGIN adaptation of Crytek Sponza © 2010 Frank
Meinl, Crytek, via Morgan McGuire. [Attribution and changes under CC BY
3.0](../../Examples/Engine.Meadow/content/sponza-NOTICE.txt).

## The cost of the larger maps

Windows 11 x64, i7-13700KF, RTX 4080 driver 617.42, clang-cl Release,
packaged Meadow `bac23c1` verified by executable hash. At native 2560 × 1440
we ran the trail with Balanced surface GI and hardware traversal. The map
sides were 2048, 4096, 4096, 2048, 2048, 4096. Each run recorded 240
unpaced Present intervals after eight warm-ups. Both maps updated 248
times per run. Submitted triangles across all views were identical.

| Map side | Two D32 maps | Run p50 range | Median p50 | Median p95 | Median p99 |
| --- | ---: | ---: | ---: | ---: | ---: |
| 2048 | 32 MiB | 8.97–9.06 ms | 9.05 ms | 11.23 ms | 11.99 ms |
| 4096 | 128 MiB | 10.58–10.76 ms | 10.70 ms | 11.92 ms | 12.72 ms |

Each column summarizes per-run nearest-rank percentiles. The **1.65 ms**
increase is a difference in whole-frame medians on this trail. It includes
queueing and presentation. We have no isolated shadow timestamps here.
Storage is the raw image payload before allocator overhead. The 8192 pair
would occupy 512 MiB. We used it only for a still.

From the [staged player](../../Examples/Engine.Meadow/README.md#run-on-windows),
repeat with the recorded executable and an empty output directory. Set
`$side` to 2048 or 4096 and give each timing run a unique trace name.

```powershell
$side = 2048
& $game --d3d12 --width 1280 --height 720 --shadow $side --demo sponza --at 2 0 1.52 -85 -38 --capture "lit-$side.ppm"
& $game --d3d12 --width 1280 --height 720 --shadow $side --demo sponza --at 2 0 1.52 -85 -38 --gi direct --capture "direct-$side.ppm"
& $game --d3d12 --width 1280 --height 720 --shadow $side --world reach --shot trail --wind 0 --capture "trail-$side.ppm"
& $game --world reach --shot trail --gi surface --d3d12 --width 2560 --height 1440 --gpu-timings --benchmark 240 --shadow $side --trace "trail-$side-1.csv"
```

Separately, we rechecked the hash of `build/rim/perfB4-flight.csv` against
the [prior flight record](../plans/measurements/m863b-win-4080.json).
Twelve of the thirteen intervals over 16.67 ms occurred in frames 0–87
after warm-up. The first 100 had a 17.87 ms p95, versus 15.05 ms over
2,000. Those twelve rows showed no pending uploads or fallback and the
uploaded byte count was unchanged. The cause remains open. Only 661 GI
timings survived the run, so they cannot characterize the whole flight.
All six short runs retained 248 GI timings each, including warm-ups.

## The tree that survived save but never appeared

![Alder Basin in the native editor before and after the edit](pre-m9/editor.png)

This one image represents all four byte-identical editor captures. In two
temporary copies of [Basin](../../Examples/Engine.Meadow/content/kit/basin.scene.json)
we used the [live editor test connection](../../Tools/NGIN.Editor/tests/Basin.py)
on D3D12, with the staged Meadow provider. We used (0, 16) at the initial
camera and repeated at (0, 10), six metres ahead. The same procedure
works at both locations.

1. Capture the untouched copy with the provider. Connect to the live
   editor on that copy. Call `view.teleport` at the test XZ without a Y
   value to request standing height. Read `view.stream` and `view.diagnostics`.
2. Use `scene.landscape.paint` for one 8 m radius disk raised 4 m. Use
   `scene.tree.set` for maple 9821 at the same center. Teleport again.
3. Undo twice, check both counts return to zero, redo twice and save.
   Verify both edits in the JSON. Reopen with the same initial camera
   and capture again. Compare the entire PPM with the original.

| XZ in metres | Standing Y before, after and after undo | Visible cells | Submitted triangles | Generic draws |
| --- | ---: | ---: | ---: | ---: |
| 0, 16 | 19.62854 m | 62 | 2,478,689 | 0 |
| 0, 10 | 15.78359 m | 69 | 2,813,237 | 0 |

The editor saved the disk and maple. The provider samples the original
[Basin height](../../Examples/Engine.Meadow/preview/Preview.cpp#L226)
and [tile generation](../../Examples/Engine.Meadow/src/TileStream.cpp#L29)
receives neither edit. The [generic viewport counters](../../Tools/NGIN.Editor/src/Display.cpp#L226)
are cleared when a provider draws. The existing camera and authored mesh
paths remain separate from this failure.

Can the next build make one edit visible across a tile boundary, undo it
cleanly and explain what the editor actually rendered?

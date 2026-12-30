# M10.11 · How much work belongs in one frame?

The [independent comparison](m1011-reference.md) addresses accuracy. These
tests ask what happens when we spread the same work across frames or reduce
the number of visibility queries. Measurements used the Windows Release
player at 640 × 360 on a shared RTX 4080. The GPU marker is **Surface
refresh**. It excludes drawing the room, display processing and CPU work.

## Spread each refinement over time

Holding the scene fixed, we compared four full surface batches against one
complete solve followed by three batches split into eight parts each. At
frame 4 versus frame 25 the RGBA16F outputs matched byte for byte within
each backend. The [optical test](../../../Examples/Engine.AfterHours/tools/TestLighting.py)
also checks that a one-batch cap holds the first frame unchanged and that
moving a receiver gives matching compute and ray-query results.

| Backend | Median refresh after first solve, full batch | Eight slices, per frame |
| --- | ---: | ---: |
| D3D12 | 2.85 ms | 0.89 ms |
| Vulkan | 4.19 ms | 0.85 ms |

Those timings used the initial limit of 4. The equality test also passed
with the selected limit of 8. Splitting work lowers the per-frame peak
after the first solve. It takes more frames, carries intermediate results
and can increase total work. The initial solve still runs in full. At eight
batches with eight slices, an uninterrupted solve finishes on frame 57.
Changing geometry or lighting before then can restart the sequence.

## Sample one light for indirect visibility

The experimental path builds a weighted reservoir of eligible local
sources for a diffuse ray hit and tests visibility for the selected source.
It still visits candidates to choose the sample. Direct lighting remains
clustered. This version has no cross-pixel or cross-frame reservoir reuse.
The default tests all qualifying sources.

We ran both orders on D3D12 with eight full batches. The two values in each
timing column are medians of frames 2–8 for the original and reversed orders.
Relative difference is the sum of absolute RGB changes divided by the sum of
the control RGB, using the final linear buffer. This includes direct light.
A small whole-image difference can hide a large change in a dim corner.

| View | All sources, ms | Reservoir, ms | Relative difference |
| --- | ---: | ---: | ---: |
| Workshop, 15 lights | 12.79 / 3.31 | 3.53 / 3.06 | 0.0745% |
| 128 overlapping, eight shadow slots | 15.26 / 14.81 | 9.89 / 5.76 | 0.1305% |

The overlap case merits further testing. Order and other work on the PC
affected the timings enough to rule out a general speedup claim. Keep
the reservoir opt-in until indirect-only error, movement and disocclusion
are measured with a variety of emitters and on additional GPUs.

## Repeat the comparison

Run from the root after staging the workshop. Reverse the order of the
methods for the second run. Keep independent output paths for each pass.

```powershell
$app = 'build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
foreach ($count in 0,128) {
    $extra = @()
    if ($count) { $extra = @('--stress',"$count",'--overlap','--shadow-budget','8') }
    foreach ($method in 'all','reservoir') {
        $base = "build/bounce-$count-$method"
        & $app --backend d3d12 --indirect surface --frames 8 --surface-batches 8 --surface-slices 1 --width 640 --height 360 --bounce-sampling $method --no-reflections --profile --linear "$base.bin" --capture "$base.ppm" @extra
    }
}
```

Read the binary buffers as little-endian half-float RGBA and discard alpha.
Use the [lighting suite](../../../Examples/Engine.AfterHours/tools/TestLighting.py)
with `--backend d3d12` and `--backend vulkan` to repeat the slicing controls.

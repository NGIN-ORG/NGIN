# M10.11 local shadow measurements

The clustered path now accepts a shadow request on every light in a
512-light scene. The primary trade-off is map resolution. A six-face point
light gets 88² per face when 512 point lights share the atlas. This is a
capacity test. A close-up of a hero light can benefit from a smaller budget.

## Design and workload

Unity HDRP describes separate cached and dynamic shadow resources and
rescaling to manage atlas pressure. [HDRP shadows](https://docs.unity3d.com/Packages/com.unity.render-pipelines.high-definition@17.0/manual/Shadows-in-HDRP.html)
informed the comparison. NGIN uses one atlas per view, reserves for disabled
requests and scales by total footprint. Walking towards a light cannot
resize its faces. When a designer sets a lower budget, camera position can
change which lights qualify. Resident IDs get a priority bonus to reduce
churn. See the [allocation and filtering rules](../../../Packages/NGIN.Renderer.Lighting/README.md#limits-and-diagnostics).

Measurements used a Windows Release build, D3D12, GeForce RTX 4080 and
Core i7-13700KF. The machine was shared. The camera-relative After Hours
stress grid used the default camera without overlap mode. Disabling GI and
reflections isolated the direct-light workload. The capture still includes
opaque, glass, volume and post effects. To repeat from a staged player,
run this from the repository root.

```powershell
$player = './build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
& $player --backend d3d12 --stress 512 --shadow-budget 512 --no-reflections --gi off --width 512 --height 288 --frames 3 --profile --capture build/shadow512.ppm
```

Use one frame for cold counters, three to inspect reuse. Repeat with
`--shadow-budget 8`, or substitute 32 and 128 for the stress count.
The eight-slot control uses the new allocation policy.

## Atlas and reuse

These are individual three-frame captures from the shared-list path
before adding the CPU hierarchy. Times are the GPU **Local shadows** marker
only. Other passes still pay to sample the maps.

| Point lights | Budget | Shadowed | Faces | Base side | D32 bytes | First frame ms | Next two ms |
|---:|---:|---:|---:|---:|---:|---:|---:|
| 32 | 512 | 32 | 192 | 344 | 99,402,240 | 0.125 | 0.007, 0.007 |
| 128 | 512 | 128 | 768 | 176 | 96,645,120 | 0.365 | 0.010, 0.009 |
| 512 | 512 | 512 | 3,072 | 88 | 95,344,128 | 1.892 | 0.024, 0.025 |
| 512 | 8 | 8 | 48 | 512 | 50,331,648 | 0.060 | 0.018, 0.017 |

Final frames had zero redraws in all four cases. The 512-light cases had
427 peak cluster candidates, 254,126 memberships and 294,912 mask bytes.
The eight-slot run retained 504 unshadowed direct lights. Atlas bytes
exclude geometry, the light table and staging and work buffers.

## Caster culling

The flat list checked every stationary batch against every dirty face.
The replacement builds a median-split bounds hierarchy per motion group
when uploading geometry. A rejected parent skips all descendants. The
same hierarchy tests whether a moving group can invalidate a face.

For three fresh one-frame launches per version at 512 slots, a temporary
`steady_clock` timer enclosed clearing and building the CPU draw lists in
`Lighting::Impl::Shadows`. This excludes building the hierarchy, testing
motion for cache validity, GPU uploads, recording draws and rasterization.
The persistent `casterTests` counter includes the motion checks.

| Visibility traversal | Bounds tested | CPU list construction, ms | Median, ms |
|---|---:|---|---:|
| Flat | 6,260,736 | 21.574, 20.177, 22.102 | 21.574 |
| Hierarchical | 373,209 | 2.284, 2.234, 3.748 | 2.284 |

All six PPMs were byte-identical. Both paths drew 3,072 faces and
12,511,488 shadow triangles on the first frame. GPU cold samples across
the six launches ranged from 1.41 to 24.52 ms under contention. Use these
as functional and work-count evidence. A stable GPU timing comparison
needs an idle machine.

## Keep coverage or keep resolution

On both D3D12 and Vulkan the final implementation produced these values
at 640 × 360 for 512 shadow requests, 512 slots and a 1024 px target.
The third frame had zero redraws in both modes. The image retains all
512 direct lights, even when some have no map. Repeat the command above
with `--shadow-size 1024` and each `--shadow-policy` value.

| Policy | Point lights with maps | Faces | Actual side | Depth bytes |
| --- | ---: | ---: | ---: | ---: |
| `coverage` | 512 | 3,072 | 88 | 95,344,128 |
| `resolution` | 4 | 24 | 1,024 | 100,663,296 |

The [optical stress check](../../../Examples/Engine.AfterHours/tools/TestLighting.py)
asserts these counts, reuse and the memory ceiling. A spot light uses one
face. For large worlds the optional [light selector](../../../Packages/NGIN.Renderer.Lighting/LightStream.md)
bounds work before the renderer sees the view. Its 100,000-source test
measures CPU selection only.

## Limits

The cap is 512 scene lights and 96 MiB of depth per view. A large number
of moving shadow casters, overlapping lights or an atlas resize can still
force substantial redraws. The fixed camera does not measure continuous
invalidation. The tests exercise one translated group and a vertical
shutter. Independent arbitrary motion requires rebuilding caster geometry.
Future comparisons should measure worst-case overlap, a moving camera,
many independently animated lights, quality around small blockers and
the cost of maps sampled by surfaces and fog.

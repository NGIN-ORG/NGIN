# M10.9 Windows review

30 December 2026 · [Journal](../../journal/m10.md) · [Trial design](../m10/validation.md)
· [Launchers and reproduction commands](../../../Examples/Engine.EffectsLab/README.md)

## What to try

From the repository root in PowerShell 7 with the Release programs staged,
run one at a time.

```powershell
$review = './Examples/Engine.EffectsLab/Review.ps1'
& $review Studio
& $review Gauge
& $review AfterHours
& $review Rowan
& $review Spillway
& $review Burst
& $review Shower
```

- In [Studio](../../guides/ngin-effects-studio.md), inspect the Spatter lane
  at tick 112. Reduce capacity to 52, fit peak demand, undo, then change
  an opacity key in Spillway and return to the weld. Gauge loads only
  the domain and a separately built inspector.
- In the workshop, **2** switches the lamp circuit and the weld together.
  Look at the vice, smoke and hot fragments. On the trail, **G** and WASD
  raise dust while walking. **Space** triggers a strike.
- At the spillway, press **H** for the mixed pass. Inspect the mist as
  the pole crosses it. In Burst, **B** cycles treatments, **V** splits the
  view and right-drag orbits. **O** compares with effects removed.

## Test environment

Windows 11 Pro, Intel i7-13700KF and RTX 4080, NVIDIA 617.42. Release
clang-cl and D3D12 for timing. Fixed tick, single camera, no presentation,
no validation layers, 32 warmup frames per process. Each measured frame
includes a wait for completion. Reading GPU timestamps, sampling the
budget and writing trace rows happen outside that interval. Peak process
working set is polled every 100 ms. GPU budget usage is sampled at the
start, every 120 frames and at the end. Treat it as a rough process
reading. It cannot resolve individual allocations or transient peaks.

The owner was using this PC. GPU clocks and competing activity were
uncontrolled. These are engineering observations. They cannot establish
the 8 GiB reference profile, the full games' frame budgets or editor
input-to-presentation latency.

| Artifact | SHA-256 |
| --- | --- |
| Frozen NGIN.Editor | `fff28cad7df638bcf183a26dc6c7b946e68161242f951cd967d79beb3713eaff` |
| External FluxDomain | `1f50b77b788c9cc84a59c3a06dd6efc4531f91f160040319b04c247bfa42a7ef` |
| External FluxStudio | `ad4d4e570a966c82f1b32d02026dfe56eea63ee194b7036221940627783f7596` |
| External GaugeInspector | `e0188af4b7d2df2cbe68bfd2b567928d0d1d5bb30474f063c3bc49c73e35b964` |
| Timed Effects Lab | `cd08dda278c05a09b20a596fb823b1c89ee9c37f2cee8cd12170fea3b559d2f1` |

## Five matched traversals

Each pair starts at tick 1 in Spillway with the moving pole and camera
tour. We alternated launch order and matched all 50,000 frame indices
and ticks. The disabled control skips the falling sheet and particle
work. The rest of the environment stays active. Times below are in ms at
2560 × 1440. [Per-run statistics](../../journal/m10/timings.txt) include
CPU submission, individual GPU intervals, memory and outliers.

| Pair | First | Off p50 / p95 | On p50 / p95 | On p99 | On worst | Paired wall p95 | Particle GPU p95 |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | Off | 3.068 / 3.655 | 2.701 / 3.288 | 3.475 | 4.306 | 0.715 | 0.176 |
| 2 | On | 3.067 / 3.639 | 2.828 / 3.541 | 3.748 | 4.166 | 0.964 | 0.175 |
| 3 | Off | 3.288 / 3.999 | 2.668 / 3.323 | 3.561 | 4.124 | 0.626 | 0.175 |
| 4 | On | 3.213 / 3.874 | 2.786 / 3.423 | 3.655 | 4.649 | 0.754 | 0.175 |
| 5 | Off | 3.227 / 3.849 | 2.887 / 3.555 | 3.813 | 4.264 | 0.853 | 0.175 |

Across the paired differences, p50 was −0.379 ms, p95 +0.794 ms and
p99 +1.121 ms. CPU simulation plus submission had a paired p95 of
+0.185 ms. The negative median persists in both launch orders. The two
paths have different submission patterns and timing distributions for
the backdrop and display. We cannot attribute the difference to a
speedup. The isolated particle interval is the more useful signal here.

The sole frame over 33.3 ms was in control five at tick 75. Of 44.755 ms,
41.877 ms elapsed inside CPU recording and submission. The backdrop and
display GPU intervals were 1.909 and 0.106 ms. There was no particle pass.
The reason for the CPU stall remains unresolved.

Peak process working set was 115.55 MiB off and 117.98 MiB on. Sampled
graphics usage reached 84.49 and 84.56 MiB respectively. Peak submitted
CPU records reached 1,285 per enabled view. The authored clip reported
zero dropped births or contact events. All control runs had zero samples
and no particle timestamps.

## Controls worth keeping

The [scaling log](../../journal/m10/scaling.txt) records one and 256
launch batches at six counts with both analytical CPU and compacted
compute evaluation. The base burst stays enabled. This isolates a
fixed-age, constant-acceleration shower. Batch generation is outside
measurement and both providers share admitted initial records. At
1,048,576 requests the draw cap is separate from the base burst.
A million requests do not imply a million independently updated,
sorted, colliding particles. The [GPU audit](../../../Examples/Engine.EffectsLab/TestPlayer.py)
checks ordered survivors and positions separately from timing.

Each visual variant used one 960-frame orbit with the same tick input,
at 2560 × 1440. Times in ms. The grid and flipbook experiments use the
same underlying burst as the sprite treatment.

| Trial | Wall p50 | Wall p95 | Particle GPU p95 | Sampled graphics MiB |
| --- | ---: | ---: | ---: | ---: |
| Burst sprites | 0.844 | 1.925 | 0.664 | 84.56 |
| Live density | 1.612 | 2.564 | 1.686 | 88.56 |
| Interpolated density | 1.685 | 2.426 | 1.479 | 88.56 |
| Flat flipbook | 0.587 | 1.275 | 0.049 | 88.56 |
| Full mist | 3.091 | 3.633 | 0.176 | 84.56 |
| Half-width and half-height mist | 2.962 | 3.642 | 0.098 | 92.06 |

The flat projection is cheap to draw but loses its silhouette edge-on.
Interpolation preserves volume at the cost of retained keys. It still
runs the same ray integration and still plays the mesh and streak
outputs. Live density supports direct injection from the current clip,
without simulating fluid transport. Half-size mist saves little in this
particular whole frame and changes transparency order. Keep sorted
full-resolution sprites as the general treatment. Use the other modes
for content where that tradeoff is acceptable.

## Longer runs and regression checks

The 5,400-tick Spillway route covered 90 simulated seconds at full
resolution. Its wall p95 was 3.699 ms and worst frame 5.003 ms.
The 108,000-tick 960 × 540 route replayed Burst with 4,096 ballistic
requests and a cap of 1,024. It ran 450 loops, equivalent to 30 minutes
of simulation accelerated offscreen. Wall p95 was 1.065 ms and maximum
4.775 ms. Peak process working set was 126.29 MiB and sampled graphics
usage reached 34.12 MiB. The compute pass measured 0.0092 ms p95.
The clip reported no rejected births or events. The independent
ballistic draw deliberately clips up to 3,072 records. Counters for that
draw are read only in the separate GPU audit.

Windows checks included the following.

- 42 editor tests, extension and MCP workflows, an isolated external
  plugin build and the older six extension plugins. The host SDK changed
  to `0x00010003`. We restaged the Effects, Materials and Spline sample
  groups and captured each on the same host. Rebuild any other native
  plugins for this version.
- Clang Release ran five compiler, runtime and World checks. MSVC Release
  ran two portable tests. The five effect cooks matched byte for byte
  between builds. World controls matched over 600 ticks and 23 events.
  The GPU shower is a separate visual workload. The gameplay proof uses
  the CPU consumer and two published views.
- NGINCliTests passed 823 assertions in 67 cases. Hello.Native staged
  and ran. A Windows restriction blocked the original temp location.
  Running the fixtures under the repository also discovered its workspace.
  A separate temporary directory on F outside the checkout solved both.
- D3D12 and Vulkan validation passed player replay and compaction tests,
  a 24-frame presented split-view burst with compute and volume rendering,
  workshop captures, and the outdoor crossing. For Vulkan we used the
  [known validation layer override](m910-review.md). The hidden-window
  presentation attempt stalled. Both ordinary visible window runs exited
  at their requested frame counts. All ten D3D12 review launcher choices
  also produced single-frame captures. The [weld check](../../../Examples/Engine.AfterHours/tools/TestWeld.py)
  tested circuit and loop behaviour on D3D12.

This review covers the staged workflows. Remaining qualification includes
a real-time 30-minute endurance run, device loss and forced queue
configurations, an idle reference machine, separate coverage and overdraw
sweeps, measured editor input latency and a raster-level transparency
reference. We did not adopt a production fluid solver, general order-
independent transparency or per-particle shadow and GI updates.

# M9.0 · Review record and proposed acceptance tests

30 December 2026 · [Current evidence](../m90/current-world.md) ·
[Design](../m90/architecture.md) · [Journal](../../journal/m90.md)

**Status.** Planning and design only. There are no M9 production timings.
The [historical Windows results](../../journal/m87.md#how-long-did-the-edit-take)
give a useful control for a resident 8 m brush. Their p95 from acceptance to
Present was 48.24 ms on D3D12 and 54.16 ms on Vulkan. The measurement
includes neither a road solve nor a full cook. The [seed enumeration](../m90/current-world.md#why-a-tree-seed-cannot-identify-a-tree)
is a new calculation against `ff6ad7e`. It reproduced 983,040 possible
sites and 819,153 distinct inputs. No GPU was needed.

## A small fixture with a calculable result

Use the central four 32 m leaf pages, plus real neighbouring inputs
and a distant unchanged control page. Start in a disposable copy of
[Basin](../../../Examples/Engine.Meadow/content/kit/basin.scene.json).
For the first ownership test use a level test surface to remove uncertainty
about grade. Repeat later on Basin with grade and crossing checks enabled.

| Input | Value |
| --- | --- |
| Anchors in metres (X,Z) | (−32,−13), (−14,−8), (0,−9), (14,−7), (32,−13) |
| Profile | Width 4 m, shoulder 1 m per side, no extra cut on the level fixture |
| Bend | Move the middle point to (0,9). Interpolate Z with smoothstep between anchors, keeping X linear. Hold the neighbouring tangents fixed so only the two middle spans change. |
| Protection | Maple 9821 at (0.25,0.25), 1.5 m radius. Repeat at (0,0). Protect oak 8002 at (17,3) with 2 m radius and preserve child 8003. |
| Habitat | Fern zone centred on (7,11) with radius 12 m. Inspect the candidate at (2,8). Check a sample inside the old tread as well. |
| Rejection | Stop at (0,0) in a second trial. The road overlaps the maple. Report clearance and leave Apply unavailable. |

**Paper calculation.** The union of changed span bounds is
X [−14,14], Z [−9,9]. Expand by 3 m for half the road plus shoulder
and a further 3 m for one local spacing operation. X [−20,20],
Z [−15,15] touches four leaf pages. Recomputing each whole page
with a 3 m input border can consult a 4 × 4 group, including 12
additional read-only leaves. If every affected ancestor is rebuilt,
the four leaves share one 1,024 m root and have four ancestors at
each of 64, 128, 256 and 512 m. That gives **21 possible changed
pages** including the leaves. Coarser output can remain byte-identical.
The historical 21-page brush result is independent of this calculation.

An interpolator with automatic neighbouring tangents, a long cut slope
or a connected watercourse invalidates the narrow bound. Exercise each
as a separate test. Recompute the footprint, explain the extra work and
compare to a clean evaluation. Never enforce a four-page limit on those
cases. An unloaded affected page must also be correct on its next load.

## Pass conditions by stage

| Stage | Required evidence before moving the corresponding feature out of review |
| --- | --- |
| M9.1 · CPU foundation | Read v1 without changing its saved meaning. Resolve both sides of zero, an exact seam, a missing neighbour, the two equal-seed cells, duplicate suppression and a stale job after undo. Compare canonical logical outputs with 1, 2 and 8 workers and at least three shuffled schedules. Use an in-memory footprint for the bend. |
| M9.2 · Terrain | Paint and erase through map, perspective and commands. Compare one-metre ground triangles, edge normals, roots, masks and collision queries. Warn on sub-sample strokes. Include cancellation, a disconnected client and undo while a worker is busy. |
| M9.3 · Roads | Use real control points. Test a valid reroute, blocked intermediate position, deletion, a steep segment and a junction. Old verge recovers, both landmarks survive, road and ground match across levels and cold reload. |
| M9.4 · Habitats | Vary density and priority independently. Check inherited masks, empty shape, last removed filter, protected sightline and a rejected candidate. UI and headless explanations match at a fixed revision. |
| M9.5 · Water | Move an outlet to the next basin. Prove the old downstream course clears, new reach flows, disconnected catchment stays unchanged, and an invalid road crossing blocks publication. |
| M9.6 · Graph | A preset and its opened graph produce identical output. Exercise units, a cycle, a missing node, a changed version, graph layout changes and one custom operation. |
| M9.7 · Art direction | Keep a generated tree, reseed, move it across a seam, delete the source and undo. Preserve pose, variant, suppression and hierarchy. Report orphaned edits and ambiguous migrations. |
| M9.8 · Cook | Exact bytes for clean vs incremental vs fresh checkout on the same target. Reject corruption, partial writes, missing assets and incompatible versions. Restore the last good index after cancellation or insufficient space. Test an edited world in a player without editor or generator dependencies. |
| M9.9 · Showcase | A second landscape at least 3,072 × 5,120 m from blank inputs. An artist completes the route, clearing, wetland, landmark and lookout without C++ edits. Independent replay, on-foot and aerial captures, cold load, flythrough, distant pages and packaging check. |

For changes affecting authoring, repeat equivalent operations through a
native window, a windowless command host and paired MCP clients. Compare
authored bytes, identities, final outputs, validation reasons and history.
Inject an outdated revision and a denied save. A clean undo restores
content and dirty status while advancing revision. A second client must
be able to observe the outcome without hijacking a preview.

## Proposed budgets

These are initial engineering targets for the fixture. They are subject
to review after the first implementation. Record large edits separately.

| Measure | Target | What to count |
| --- | ---: | --- |
| Pointer feedback | p95 ≤ 33 ms | Accepted motion to first presented handle and influence outline. Distinguish stale terrain. |
| Resident local edit | p95 ≤ 100 ms | Acceptance to first successful Present containing the complete changed local revision, including nearby pages. Keep the existing brush as a control. |
| Paired command | p95 ≤ 200 ms | Read state, guarded resident edit, then confirmation of the displayed revision. Report queue time separately. |
| Draft CPU work | p95 ≤ 50 ms | Resident four-leaf fixture through evaluated replacement data, excluding upload. Compare to the historical CPU sector test only as context. |
| Warm incremental cook | p95 ≤ 1 s | Local bend to validated and published index. Count pages read, evaluated, reused, rewritten and bytes written. Zero writes to unrelated page payloads. |
| Large solve | First scope or progress ≤ 250 ms, cancel acknowledged ≤ 250 ms | Separate actual drain time, work discarded, remaining tasks, peak memory and scratch disk. No hard full-world duration until a cold baseline exists. |
| Streaming | No unbounded growth | Record CPU/GPU bytes, queues and outstanding uploads over 100 edit/undo pairs. Require return to the declared cache bounds after settling. Reject a result that achieves latency by leaking pages. |

The local targets overlap. Never add CPU, GPU and Present times. The
[player gates](../ngin-engine-forest.md#quality-and-performance-gates)
still govern the final package. A simple planning estimate illustrates
why content size matters. At 96 × 160 leaf pages, even 1 MiB per leaf
would occupy 15 GiB before parents, prior generations or scratch space.
Measure a representative sector, estimate amplification and check free
disk space before a full cook.

### Measurement protocol for implementation

1. Pin commit, content digest, compiler and options, OS, CPU, GPU,
   driver, worker count, API, profile, viewport, seed, camera and path.
   Record desktop activity. Use Windows Release and time D3D12 and
   Vulkan separately from validation. No WSL runs are required.
2. Warm the camera and page set, then collect five runs of 20 alternating
   changes per backend. Also collect five cold starts, an unloaded
   crossing, a fast turn and a cancelled basin solve. Label cold data
   individually. Never mix them into the resident distribution.
3. Use a monotonic clock and correlate command, worker, upload and
   displayed revision. Record p50, p95, maximum and all misses. Report
   run-to-run spread and delayed observations. Repeat on a quiet machine
   before treating a shared-desktop timing change as a regression.
4. Archive raw traces with hashes, visible before/after clips, changed
   page lists, rejected candidate reasons and the first mismatch.
   Include a 2D project and a headless game as dependency controls.
   Debug full vs incremental disagreements before optimizing timings.

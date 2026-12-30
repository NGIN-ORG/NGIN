# M9.9 · Windows review

30 December 2026 · [Milestone journal](../../journal/m9.md) ·
[Original fixture and targets](m90-review.md) · [Editor](../../guides/ngin-editor-world.md) ·
[Export](../../guides/ngin-world-cook.md#export-a-world-for-review)

The review used Windows 11 Pro 10.0.26300, clang-cl 22.1.8 Release,
a Core i7-13700KF and RTX 4080 with driver 32.0.16.1742. The desktop
was shared. These are engineering observations, with no isolated
baseline or cross-platform inference. The editor and cooker were staged
from the M9 sources at `237199d`. The export, independent CPU flight
and live test scripts are included in `ca9659e`. NGIN.Base is pinned
to `372d437`. Vulkan runs disabled the local Overwolf layer
`VK_LAYER_OWE_EXTMEM` for the process. Validation and timing runs were
separate. No WSL runs were made.

## Move anchor 3, then undo

The [live test](../../../Tools/NGIN.Editor/tests/Mere.py) opens a private
copy of Rowan Mere, with the terrain layout and Meadow preview. One
client proposes a bend. A second connection cannot commit the first
client's draft. Disconnecting its owner restores the original fern mask
and clean state. Save without authorization and a stale undo are rejected.
After warm-up we measured 100 consecutive redo/undo pairs per API at
the original camera, with one client writing and another reading.
Both returned to clean content and left the scene bytes intact.

| Interval in milliseconds | Median | p95 | Maximum | Over target |
| --- | ---: | ---: | ---: | ---: |
| [D3D12](../../journal/m9/live-d3d12.csv) accepted edit to Present | 65.80 | 78.45 | 84.41 | 0 / 200 above 100 |
| D3D12 read, guarded command and confirmation | 172.35 | 206.69 | 224.11 | 24 / 200 above 200 |
| [Vulkan](../../journal/m9/live-vulkan.csv) accepted edit to Present | 69.72 | 76.69 | 87.81 | 0 / 200 above 100 |
| Vulkan read, guarded command and confirmation | 161.27 | 180.96 | 186.84 | 0 / 200 above 200 |

Each trace contains revisions 6 through 205. The Present metric comes
from the first successful swap after the preview revision advances.
The longer interval includes the client state read, transport, write,
and observation of the changed revision with no pending page work.
The intervals overlap. Neither measures pointer feedback. At each
confirmation we saw 271 resident pages, zero pending work and zero
denials. Resident bytes alternated between 378,781,748 and 379,378,928.
This only bounds the tracked terrain allocation. The D3D12 confirmation
p95 missed the proposed budget. Retest on an idle desktop with separate
queue timing before tuning the command loop.

## Build and playback

| Test | Result |
| --- | --- |
| [Signed site control](../../../Examples/Engine.Meadow/tests/Generation.cpp) | 64 pages, 4 replacements, 1/2/8 workers and 3 schedules per worker count. Clean, incremental and restored results match. |
| [Mere geometry](../../../Examples/Engine.Meadow/tests/Directed.cpp) | 15 comparisons covering the original, reroute, undo, lake and coarser stands. Matching indices, vertices, normals, root height and grass grids. |
| [Level sector](../../../Examples/Engine.Meadow/tests/WorldCookTest.cpp) | Clean 705.81 ms with 1 worker. Incremental 187.99 ms with 3. Separate clean 474.85 ms with 2. Validation included. |
| Storage | Four edited pages and 1,028 reused. New chunks required 3,926,544 of 63,219,144 B. Immutable chunks group 16 leaves, so rewriting a chunk also copies unaffected leaf records. |
| Reader | Live and baked geometry matched on 173 resident pages. Corrupt and missing data, version mismatch, cancellation during a write and inadequate scratch budget exercised. Maximum observed dense page was 12,889,268 B under the 32 MiB cap. |
| Full Rowan Mere | 15,360 playable leaves plus 20 horizon records. Clean 6.18 s with 6 workers. Unchanged 2.48 s with 3 workers and zero new payloads. Complete validation remains a cost on a cache hit. |
| Independent export | From a fresh checkout of the scene file with the same staged kit, 7.28 s with 4 workers. All 980 chunk names and bytes and the index matched the first cook. A full fresh build of every dependency was not repeated. |
| CPU route | 4,801 samples from tick 0 through 4,800. Minimum ground clearance 1.35709 m. Digest `e301b8d5dceea010` in both players. Northwater's index is rejected for Mere. |

The full index and payloads total 942,904,616 bytes. The index SHA-256
is `cab448a496b28eae7d138fa75497aa587c273fa1027bd39a26de45788178518c`.
The original live and packaged D3D12 images at key zero, 1440 × 810
with Surface GI, matched byte for byte. The original PPM SHA-256 is
`6a1690cae6dcb8d53c4b414ca0f8af6e20fe7d1f85861e891ac3931212eabf70`.
The journal stores lossless PNGs. This checks one view, separately
from the streaming and route tests.

### Accelerated 80-second route

We ran the exported player at 1280 × 720, with hardware Surface GI,
balanced profile, half-resolution GI, eight warm-up frames and 480
unpaced presents per API. The camera travels from (−15, 18.7, −8)
to (196, 305, 339) over those frames. Each accelerated frame samples
a different fraction of the authored path. Use real-time playback to
assess visible transitions.

| API and frame trace | Median | p95 | p99 | Maximum |
| --- | ---: | ---: | ---: | ---: |
| [D3D12](../../journal/m9/flight-d3d12.csv) | 6.03 ms | 10.51 ms | 13.92 ms | 25.64 ms |
| [Vulkan](../../journal/m9/flight-vulkan.csv) | 5.02 ms | 7.73 ms | 9.24 ms | 10.67 ms |

Both paths finished with 427 resident pages, 672,584,872 tracked
streaming bytes and no outstanding loads. Peak pending work was 12.
No sampled interval exceeded 33.33 ms. The route alone does not test
eviction over hours, very low memory or a slower adapter.

## Reproduce

After [staging and exporting](../../guides/ngin-world-cook.md#export-a-world-for-review),
run these commands at the checkout root in a Visual Studio developer
PowerShell. The MCP test creates its own editor window and uses a
temporary copy. Close other test windows first for cleaner timings.

```powershell
.\Examples\Engine.Meadow\tests\Check-Directed.ps1
.\Examples\Engine.Meadow\tests\Check-WorldCook.ps1
.\Examples\Engine.Meadow\tests\Check-Basin.ps1
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Mere -Api d3d12 -Verify
foreach ($api in 'd3d12', 'vulkan') {
    python -B Tools/NGIN.Editor/tests/Mere.py $api --pairs 100 --trace "build/live-$api.json"
    & .\build\Review\bin\Engine.Meadow.exe "--$api" --world reach --scene build/Review/world.scene.json --baked-world build/Review/world.ngworld --gi surface --shot flight --width 1280 --height 720 --benchmark 480 --gpu-timings --trace "build/flight-$api.csv"
}
```

Open review items from M9.0 include separately timed pointer feedback,
a five-run cold-start distribution, measured cancellation response on
large solves and independent artist review. A passing fixture does not
establish a p95 for a full-world incremental cook. Repeat the busy-desktop
measurements before changing budgets.

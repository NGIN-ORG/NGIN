# M6 Windows review · Alder Reach

**28 December 2026.** Source `e4718756422142fe0857220e65fe1d7bc93ae378`.
[Play and build instructions](../../../Examples/Engine.Meadow/README.md) ·
[Illustrated journal](../../journal/m6.md) ·
[Captured output, binary and image hashes](m6-win-4080.json).

Windows 11 Pro, Intel Core i7-13700KF, NVIDIA RTX 4080, driver 617.42,
clang-cl 22.1.8 Release, Ninja, CMake 3.31.4. One Windows machine. No WSL
run. The previous [Vulkan investigation](m51-review.md) applies here.
Validation runs used Khronos 1.4.372 from the local test folder and
excluded `VK_LAYER_OWE_EXTMEM` for the process. The loader printed the
corresponding exclusion warning. Stock-layer behavior remains unverified.

## Review in five minutes

1. Open `./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Meadow -Api d3d12`.
   Inspect **Latch gate** with the [material, graph and mesh
   controls](../../guides/ngin-editor-assets.md). F8 switches to the
   editing proxy and back. Press F5 and walk forward. The shut gate
   stops the player. Press E, jump with J at the log and find marker 06.
2. Run the standalone game. Save with F5 while the gate is moving,
   leave the area, restore with F9 and walk the route in reverse.
   Jump the log on the return trip too.
3. Watch `--shot crown` and `--shot edge` at normal speed. Look for
   bright edges around the leaves, sliding shadows, repeated tree
   shapes and the transition out of the dense grass. Compare the same
   viewpoint with `--supersample`. The shots still need artistic review.

## Checks

| Surface | Observed result |
| --- | --- |
| Asset cook | The [offline test](../../../Examples/Engine.Meadow/tests/Cook.mjs) regenerated the starter JSON and reproduced the 19,195,156-byte tree kit twice. Missing and truncated inputs left the last good output intact. Both staged gameplay packs matched by SHA-256. |
| Assets | 6/6 CTest cases passed, including collision and in-memory cooking. The arch fixture compares a blocking convex hull with a compound opening. Stale collision revisions are rejected. |
| CLI and staging | All 67 CLI cases passed, 764 assertions. Validated Hello.Native and all three Meadow manifests. Staged Release products through the CLI. The replay PE imports the C++ and Windows runtimes without graphics DLLs. Neither gameplay product depends on the editor. |
| Editor | 38/38 CTest cases passed. Both Meadow and Briar passed `-NoBuild -Verify -Validation` with D3D12 and Vulkan, including F8, 30 play ticks and switching among three projects. The Meadow D3D12 window also presented 12 frames and the lightweight verification passed. |
| Live edits | Set mesh 101 roughness from 0.74 to 0.33. Reimport of the 28 authored inputs retained the override across 16 uses. Undo restored the inspected material. The separate asset fixture changes a source, corrupts it, then checks that the last valid revision, recipes and history survived. |
| Runtime | The [parity test](../../../Examples/Engine.Meadow/tests/Parity.py) compared both headless entry points, a D3D12 drawn replay and a live native editor over MCP. The windowed validation replay also won. Live Keep Pose, undo and an unsaved gate trigger followed by undo passed. A separate headless run used the baked gate pack and collider. |

The default Windows temporary directory refused to launch the generated
CLI fixture's `MathTests.exe` twice. A trial inside `build/m6` allowed the
launch but inherited NGIN's workspace in the standalone-project case.
The full unmodified suite passed using an isolated folder outside the
checkout. The first two contexts remain environment-specific failures.

### Route controls

The fixed clock is 60 Hz. Hold W for 450 ticks, also press E at tick 149
and J at tick 260, then release for 90 ticks. Tick numbers here count
completed updates. The headless checks also exercise a latch-only v1
save, invalid saves and a v2 mid-lift restore at tick 177. Each subsequent
step compares the restored eye, direction and gate matrix with an
uninterrupted run.

| Trial | Tick | Z in metres | Lift out of 56 | Won |
| --- | ---: | ---: | ---: | --- |
| Gate closed | 540 | 6.3491 | 0 | No |
| Gate lifted, no jump | 540 | 0.4801 | 56 | No |
| Complete route | 540 | −8.6760 | 56 | Yes |
| Restore after eviction and return through gate | 860 | 8.9240 | 56 | Yes |

The live editor reported Z = −8.6759777069 and “Survey 06 reached”.
The comparison accepts a horizontal distance below 0.0001 m from the
rounded replay report. Only the transformed gate collision is evicted
beyond 11 m. The mesh remains resident. This exercises persistence across
a local lifetime boundary. M8 will address streaming.

## Present intervals

Two launches per configuration, eight warm-up frames per launch, then
240 unpaced presents across the six authored camera keys. Each result
uses wall time between completed Present calls. Percentiles use nearest
rank. These include presentation and CPU submission effects and exclude
startup. Validation and readback were off for these runs. Fixed 2048²
sun shadow, 134 snapshot instances, no dynamic resolution.

| API and output | Average FPS | p50 ms | p95 ms | p99 ms | Maximum ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| D3D12 2560×1440 | 302.8 / 301.9 | 3.24 / 3.33 | 4.21 / 4.20 | 4.48 / 4.41 | 5.03 / 4.56 |
| Vulkan 2560×1440 | 313.6 / 313.0 | 3.24 / 3.21 | 4.06 / 4.02 | 4.28 / 4.41 | 4.32 / 4.96 |
| D3D12 1440×810 | 434.5 / 436.4 | 2.19 / 2.17 | 3.25 / 3.42 | 4.04 / 3.68 | 4.08 / 3.84 |
| D3D12 1440×810, 2× each dimension | 292.6 / 296.0 | 3.40 / 3.38 | 4.37 / 4.34 | 4.94 / 4.75 | 5.76 / 5.42 |

The editor's 60-sample lit position test measured p95 from edit to
offscreen GPU completion of 6.14 ms on D3D12 and 7.17 ms on Vulkan.
Those tests include validation. They do not measure display latency.
The short camera runs cannot predict open-world throughput or rank GPUs.

## Motion sensitivity

At 1440×810, repeat the same offscreen render byte for byte. Turn the
centre ray right by a quarter pixel, holding time and pose fixed. For
each pixel, weight the differences in the display RGB bytes by 0.2126,
0.7152 and 0.0722 and round the absolute result. The last column counts
pixels with a value over 32 out of 1,166,400.

| View | Mean | p95 | p99 | Over 32 |
| --- | ---: | ---: | ---: | ---: |
| Meadow, D3D12 native | 5.177 | 22 | 46 | 26,563 |
| Meadow, D3D12 supersampled | 4.869 | 20 | 38 | 18,368 |
| Edge, D3D12 supersampled | 3.192 | 14 | 29 | 8,467 |
| Crown, Vulkan supersampled | 3.734 | 14 | 32 | 11,505 |

The meadow comparison reduced the count by 30.9% at a cost of about
1.2 ms in the median Present interval for the camera run. Keep the
higher setting optional. Projection changes the displacement off-axis,
and real detail moving also changes these values. This is a sensitivity
probe. It cannot separate shimmer from correct motion. Advancing wind
alone by 0.85 s changed 491,061 meadow pixels at the higher quality
setting using a sum of absolute RGB changes above 12.

## Reproduce

First follow the [stage instructions](../../../Examples/Engine.Meadow/README.md)
including the replay and launcher. Use the same developer environment
and configured Windows test trees as the [previous review](m51-review.md).
For Vulkan validation, select the current Khronos layer in the test shell
as described there. The benchmark loop starts visible player windows.

```powershell
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
foreach ($api in '--d3d12','--vulkan') {
    1..2 | ForEach-Object { & $game $api --width 2560 --height 1440 --benchmark 240 }
}
1..2 | ForEach-Object { & $game --d3d12 --width 1440 --height 810 --benchmark 240 }
1..2 | ForEach-Object { & $game --d3d12 --width 1440 --height 810 --benchmark 240 --supersample }
& $game --d3d12 --width 1440 --height 810 --verify --validation --shot meadow
& $game --d3d12 --width 1440 --height 810 --verify --validation --shot meadow --supersample --capture build/m6-meadow.ppm
& $game --d3d12 --width 1440 --height 810 --replay --validation
python -I Examples/Engine.Meadow/tests/Parity.py
ctest --test-dir build/assets-win -R '^Assets[.]' --output-on-failure
ctest --test-dir build/editor-win -R '^Editor[.]' --output-on-failure
```

For the CLI fixture use a separate PowerShell developer session with
`$env:TEMP` and `$env:TMP` pointing to an existing directory under
`$env:LOCALAPPDATA\NGIN\Tests` and run
`.\build\dev\Tools\NGIN.CLI\tests\NGINCliTests.exe`. No machine-wide
settings were changed.

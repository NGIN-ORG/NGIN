# First Windows graphics baseline

On 2026-12-27 the native Windows build of Briar ran on both D3D12 and
Vulkan on one RTX 4080. Use this machine as a development reference.
The [run record](briar-win-4080.json) contains the measurements for all
40 runs, build revisions, settings, driver strings, capability snapshots,
commands and capture fingerprints. The results describe the procedural
prototype. Shipping budgets still require the production scene.

## What ran

The host used Windows 11 Pro build 26300, an i7-13700KF, 32 GiB of RAM,
NVIDIA driver 617.42 and the Balanced power plan. The checkout was on a
file-backed virtual disk. GPU clocks followed the driver's policy. Release
builds used clang-cl 22.1.8, Ninja, CMake 3.31.4, Vulkan SDK 1.3.250.1 DXC
for SPIR-V and Windows SDK 10.0.26100.0 DXC for validated DXIL.

Both providers exposed three queue indices, a 64-bit graphics timestamp
counter with a 1 ns period and native mesh and task shader capability.
The tested path used counted indexed draws. D3D12 reported a 16,384²
texture limit and 4,096 sampled images per layout. Vulkan reported
32,768² and 1,048,576 respectively. The material stress case exercised
4,096 entries on each. A limit query alone cannot establish throughput,
queue overlap or practical residency.

## Frame delivery

Three runs per resolution used 30 warmup presents and 600 measured
intervals each. The same trail advanced one 1/60 s simulation step per
frame with wind, daylight, HUD and a 2048² sun map. VSync was requested
off. The player checked the acquired image dimensions, including when
the window extended beyond the desktop. Validation and tracing were off.
Each column gives the median of that metric across runs. Rates count
successful application presents. The compositor can pace or discard frames.

| Render extent | D3D12 presents/s | p95 ms | p99 ms | Vulkan presents/s | p95 ms | p99 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 1280 × 720 | 1,158.4 | 2.830 | 3.469 | 1,669.9 | 0.855 | 1.009 |
| 1920 × 1080 | 947.0 | 2.936 | 3.457 | 1,313.9 | 1.072 | 1.196 |
| 2560 × 1440 | 794.0 | 2.836 | 3.291 | 971.4 | 1.395 | 1.513 |
| 3840 × 2160 | 529.7 | 2.674 | 3.003 | 553.8 | 2.416 | 2.604 |

At 1440p, three more runs with `--still-air` reached median rates of
846.0 and 1,135.5 presents/s respectively. This switches off wind and
allows reuse of unchanged sun depth, so the difference covers both effects.
D3D12 p95 rose to 3.102 ms even as its average rate improved. At 4K the
two APIs' rates were closer. Measure shadow work and pixel cost separately
before changing quality or preferring one provider.

## Where host time went

Five additional runs per API used 10,000 measured intervals at 1440p,
wind enabled and `--trace`. The longer route covers different views and
includes two extra clock reads per frame. Keep these results separate
from the short sweep above. Each p95 is the median of five run p95s.
The worst column covers all 50,000 intervals on that API.

| API | Poll and acquire p95 ms | Update through submission p95 ms | Present p95 ms | Whole interval p95 ms | Whole interval p99 ms | Worst ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| D3D12 | 0.003 | 1.646 | 0.187 | 1.775 | 2.622 | 26.836 |
| Vulkan | 1.038 | 0.334 | 0.210 | 1.403 | 1.605 | 6.255 |

The three durations in each CSV row reproduced the recorded rate, p50,
p95, p99 and maximum in all ten runs. No interval exceeded 33.3 ms.
D3D12 run five, sample 22 took 26.8355 ms, including 26.6639 ms between
acquisition and presentation. That span includes simulation, extraction,
frame-slot fence waits, recording and submission. Vulkan spends more host
time acquiring an image. Phase percentiles describe different observations
and cannot be added. The next measurement should separate slot waits from
recording, then correlate both with GPU timestamps.

## Correctness

The repository CLI validated, built, staged and launched all three demos
on both providers. Native checks used the D3D12 debug layer and Vulkan
synchronization validation. D3D12 checks also passed a separate GPU-based
validation run.

- Windows CTest passed 14 Briar, 21 graphics, six Harbor and two asset
  tests, plus 13 D3D12 repeats with GPU validation. The separate CLI
  suite passed 65 of 66 cases. Defender blocked the temporary executable
  in the CMake project-system fixture. The engine executables and shader
  generator ran with security settings unchanged.
- Hello.Graphics verified IDs, indirect arguments and pixels for 25,008
  of 100,032 candidates. Both providers passed texture replacement, transient
  reuse, two-window presentation, UI readback and CPU-to-HLSL camera tests.
- Harbor counted 598 and 698 groups in its 512 × 288 verification views.
  Each provider made 24 replacements including eight evictions.
- At 1280 × 720 Briar found 1,909 forest and 934 voxel clusters. Zero
  pixels exceeded the culling tolerance in either world. The block edit
  changed 102,807 pixels and undo restored the view on both providers.
- Comparing opening captures **between** APIs at 1280 × 720 found four
  Briar pixels and 66 Harbor pixels above a summed absolute RGB difference
  of 20. These are observations, with no cross-API golden threshold approved.
  The culling test compares full and culled images **within** one API.

## Reproduce

Use an x64 Visual Studio developer shell. For the [Hello.Graphics harness](../../../Examples/Hello.Graphics/README.md#run-the-native-test-suite)
specify both `-DCMAKE_C_COMPILER=clang-cl` and `-DCMAKE_CXX_COMPILER=clang-cl`
when building the UI dependencies. Include the D3D12 provider tests.
Use the [Harbor checks](../../../Examples/Graphics.Harbor/README.md#capture-and-test)
and these commands from the workspace root for Briar.

```powershell
cmake -S Examples/Engine.Forest -B build/briar-win -G Ninja -DCMAKE_CXX_COMPILER=clang-cl -DCMAKE_BUILD_TYPE=Release -DNGIN_FOREST_WINDOW=ON -DNGIN_FOREST_VALIDATION=ON -DNGIN_ENGINE_BUILD_TESTS=ON -DNGIN_PLATFORM_BUILD_TESTS=ON -DNGIN_PLATFORM_WINDOW_TESTS=ON
cmake --build build/briar-win
ctest --test-dir build/briar-win --output-on-failure --no-tests=error
.\build\briar-win\Engine.Forest.exe --d3d12 --width 2560 --height 1440 --benchmark 600 --record build/day.json
.\build\briar-win\Engine.Forest.exe --vulkan --width 2560 --height 1440 --benchmark 10000 --record build/long.json --trace
```

Repeat with each provider and extent, naming each report separately.
See [Briar's measurement contract](../../../Examples/Engine.Forest/README.md#compare-frame-delivery).
The old SDK layer reported a semaphore lifetime error at shutdown.
The [same binary passed with current present-fence tracking](../../../Packages/NGIN.Graphics.Backend.Vulkan/README.md#native-checks).
The test shell used Khronos 1.4.372 via `VK_LAYER_PATH` and excluded only
the broken third-party `VK_LAYER_OWE_EXTMEM` overlay via `VK_LOADER_LAYERS_DISABLE`.
The loader had reported a missing `vkGetInstanceProcAddr` in that overlay.
No machine-wide settings changed.

Native Linux, a constrained reference machine, other GPU vendors,
GPU pass timings, sustained memory pressure, device loss and display
latency remain open. The separate WSL checks used GCC 15.2, Mesa 25.2.8
OpenGL through D3D12 and software Vulkan on llvmpipe. All 15 Briar, nine
graphics and two asset tests passed. The two camera checks agreed with
Foundation and the cooked pack matched Windows byte for byte.

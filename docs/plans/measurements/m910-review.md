# Windows extension review through M9.10.9

30 December 2026 · [Journal and captures](../../journal/m910.md) · [SDK guide](../../guides/ngin-editor-extensions.md) · [Original acceptance cases](../m910/third-party.md)

## What ran

Windows x64, clang-cl Release, GeForce RTX 4080. The staged editor had
SHA256 `0d89252790f868a2bfcfcce340470b77032088b5d842afc1346acefa858529e9`
before and after the integration run. The separate editor test build had
a different executable digest. We ran the same external workflow against
both. These identities describe local builds and are unsuitable as
approvals for another installation.

| Check | Result |
| --- | --- |
| Asset library | Seven tests passed, including the versioned recipe codec and CPU graph cook. |
| CLI | 67 cases and 807 assertions passed on the final run. The native Hello example staged and ran. The [delivery fixture](../../../Tools/NGIN.CLI/tests/test_plugin_delivery.py) exercised a named package, a physical plugin, staging, failures and a second consumer. |
| Editor | 42 of 42 tests passed with the normal workspace, live window checks and validation enabled. Seven focused tests passed with Landscape compiled out. |
| Native shell | The [palette tests](../../../Tools/NGIN.Editor/tests/PaletteTests.cpp) cover placement and input. The [dock tests](../../../Tools/NGIN.Editor/tests/DockingTests.cpp) exercise extra panels and missing providers. The [lifecycle test](../../../Tools/NGIN.Editor/tests/ExtensionTests.cpp) covers registration failures, ordering, focused toolbar clicks and retirement with a draft. |
| Automation | The isolated, live two-client and 512-command stress cases passed. The stress fixture forces native reply pagination and checks stale continuation. We also exercised a Windows short temp path and changed the test to resolve its canonical path before approving the DLL. |
| Independent tools | Six DLLs and one player built from clean source copies outside the checkout. The compile included only the public SDK header and the examples' own files. The player received no SDK include path. The domain, timeline and stack tests passed, along with the standalone material input test. |
| Data | The [workflow](../../../Tools/NGIN.Editor/tests/ExtensionWorkflow.py) checked static versus DLL bounds, digest rejection, missing dependencies, grant filtering, invalid graphs, history, equal recipe and pack bytes, disk conflict, recovery and replay equivalence at ticks 0, 60 and 240. |
| GPU | All six sample choices presented on D3D12 for ten frames each. Effects, Materials and Spline presented on Vulkan for eight frames each. The lit scene, mesh swatch and CPU image paths all ran. |

The initial Vulkan checks reported the Overwolf external-memory overlay
failing to expose its entry point. With that overlay removed the installed
1.3.250 layer still reported `VUID-vkDestroySemaphore-semaphore-01137`
during five windowed tests. The repository's previously used Khronos
1.4.372 layer passed all ten Vulkan cases on the same binaries. We changed
the validation environment for those processes only. We did not change
graphics backend code or remove any validation checks. The old-layer
discrepancy remains reproducible on this setup.

### Local deployment inventory

| File | SHA256 prefix | Deployment role |
| --- | --- | --- |
| `Extension.hpp` | `fac1f6493b3b2141` | Public include |
| `mcp.py` | `755d43627cbe025b` | Host adapter |
| `Survey.dll` | `859e53350a170980` | Scene query |
| `Fieldcraft.dll` | `345c8ed3def59599` | Mesh recipe inspector |
| `Route.dll` | `22e831431014469d` | Road panel and viewport overlay |
| `StudioDomain.dll` | `ff08036bb2535e4a` | Effect codec, commands and curve service |
| `ReelTimeline.dll` | `f5d80a37f03b5322` | Timeline and envelope |
| `DetailStack.dll` | `47451dc8391d4537` | Alternate effect inspector |
| `EffectPlayer.exe` | `73699c02f3ca2503` | Independent cook and headless simulation |

## What did a plugin cost here?

The [measurement script](../../../Tools/NGIN.Editor/tests/MeasureExtensions.ps1)
keeps the same staged editor, Grove scene, camera and inspector. The idle
and active runs load the same DLL. Its active callback submits a 256 × 144
RGBA8 image over the viewport. It recorded 111 uploads per windowed run,
including preflight and warm-up. The inspector commits 100 measured edits
per run. We reversed run order in the middle repetition.

| Median of three runs | Ready, ms | Exit, ms | Private bytes | Commit to Present p50, ms | p95, ms |
| --- | ---: | ---: | ---: | ---: | ---: |
| No DLL | 34.58 | 3.95 | 2,023,424 | 5.90 | 6.98 |
| Idle DLL | 37.43 | 3.87 | 2,326,528 | 5.83 | 6.98 |
| Active canvas | 33.78 | 3.86 | 2,318,336 | 5.73 | 7.03 |

Ready, exit and private memory come from separate headless invocations.
Ready ends at the first state reply. Exit starts at stdin closure. The
read-only catalog stayed at 31 commands and a 12,168-byte reply.
The synthetic plugin contributes an overlay only. The actual canvas runs
during the windowed timing test. These measurements do not represent the
full simulation cost of Embers.

The [raw results](m910-win-4080.json) show overlapping p95 ranges. The
desktop was shared and we did not flush OS caches. Treat first use and
repeat runs as local observations. A controlled cold boot, per-frame
allocation counts, input-to-photon timing and a larger hardware sample
are still open. No performance guarantee follows from these numbers.

## Reproduce

Use the [launcher instructions](../../guides/ngin-editor-extensions.md#try-the-samples)
to stage Effects, Materials and Spline. Run from a Windows x64 developer
shell. The local CMake paths below refer to the dedicated editor test trees.
On another machine substitute the corresponding configured output paths
and the directory containing the Khronos validation manifest.

```powershell
$env:VK_LAYER_PATH = (Resolve-Path build/vk-investigate).Path
$env:DISABLE_OWE_VULKAN_LAYER = '1'
ctest --test-dir build/editor-win -R '^Editor\.' --output-on-failure
ctest --test-dir build/editor45-preview-win -R '^Editor\.(Controller|Docking|Palette|SceneCommand|WorldReplay|Spline|Extension)$' --output-on-failure
$bin = 'build/editor/app/stage/bin'
$pack = 'build/players/Engine.3D/actions/generated/content.ngap'
python -I Tools/NGIN.Editor/tests/ExtensionWorkflow.py --editor-dir $bin --pack $pack
python -I Tools/NGIN.Editor/tests/ExtensionWorkflow.py --editor-dir $bin --pack $pack --external
$paired = @('--editor', "$bin/NGIN.Editor.exe", '--pack', $pack, '--scene', 'Examples/Engine.Scene/content/grove.scene.json', '--studio-domain', 'build/editor/extensions/StudioDomain/stage/plugins/StudioDomain.dll')
python -I Tools/NGIN.Editor/tests/McpTests.py @paired --catalog-stress --native build/editor-win/EditorCommandTests.exe
python -I Tools/NGIN.Editor/tests/McpTests.py @paired --live
.\Tools\NGIN.Editor\tests\MeasureExtensions.ps1 -Pairs 3
```

The second editor test tree has `NGIN_EDITOR_LANDSCAPE=OFF`. The regular
ngin project includes the stock tool and supports `--no-landscape` at
startup. The optional implementation still shares the shell's built-in
Landscape panel identity and guarded entry points. Route is a separately
built SDK client. We have not converted every stock panel into a DLL.

## Review boundaries

- One versioned JSON document can accompany a scene. Several views can
  share it. The startup path rejects an explicitly requested missing
  domain. A saved dock without its provider retains a placeholder.
  A read-only session for an unknown file type is still future work.
- The replacement spline targets Rowan Mere. A different terrain model,
  a production particle system and programmable shaders need their own
  compatible providers and runtimes.
- We exercised floating windows, layout restore, pointer cancellation and
  normal swapchain use. Physical cross-monitor dragging, forced GPU loss
  and recovery of active external canvases remain unverified.
- Shortcut conflicts are reported when invoked. A persistent conflict
  browser and scrolling for long menus remain open.
- Only trusted, matching Windows binaries are supported for dynamic
  loading. Native hot reload, an untrusted code sandbox and a stable
  cross-compiler ABI were outside this milestone.

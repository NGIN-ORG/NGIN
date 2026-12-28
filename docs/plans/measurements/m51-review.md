# M5.1 Windows review · Editor commands

Tested revision `443b9485ecf2e623cfcabcd58144e306234928a3` on Windows 11
Pro, i7-13700KF, RTX 4080, driver 617.42. Release, clang-cl 22.1.8, Ninja,
CMake 3.31.4 and Python 3.11.9. The [measurement record](m51-win-4080.json)
identifies the local binaries, packs, captures and logs by SHA-256. Build
outputs and raw machine logs stay local. The [journal](../../journal/m51.md)
retains the figures, experiment and reasoning.

## Try the build

Use the [Windows build prerequisites](../../contributing/building-ngin.md)
in an x64 developer PowerShell with a built `ngin` CLI, DXC and a working
desktop. The first launch stages the editor and Briar. On an already
staged build add `-NoBuild`. In the window press **F1**, type **view**, move
through results and press **Escape**. Search for **example.bounds** to
run the sample extension.

```powershell
$env:CC = $env:CXX = 'clang-cl'
$env:CMAKE_GENERATOR = 'Ninja'
.\Tools\NGIN.Editor\Open-Editor.ps1 -Api d3d12 -Scene Briar -Verify
.\Tools\NGIN.Editor\Open-Editor.ps1 -NoBuild -Api d3d12 -Scene Briar
```

[Use an isolated or paired command host](../../guides/ngin-editor-automation.md).
Pairing is opt-in. The [MCP guide](../../../Tools/NGIN.Editor/docs/mcp.md)
documents grants, connection ownership, protocol versions and cancellation.

## What passed

| Check | Evidence |
| --- | --- |
| Package | Cook fixture, session and inspector passed. Group preview checks cover cancellation, invalid edits, revision changes and one-step undo. |
| Native tool | 37/37 `Editor.*` tests passed in 26.61 s, including live D3D12 and Vulkan checks with standard API validation. The registry contained 132 commands including local controls. Grants and host capabilities limit discovery and execution. |
| Parity | One clean Grove copy per path. Typed inspector input and two headless MCP protocol runs saved identical bytes for the same final translation and tint. The [test](../../../Tools/NGIN.Editor/tests/McpTests.py) checked reopening and stepping play. Native field commits and grouped agent edits have different undo granularity. |
| Live collaboration | Two local MCP adapter processes, one D3D12 window and a read-only reviewer. A synthetic Win32 Ctrl+Z reached only the test window. Peer inspection and redo, stale versions, disconnect rollback, camera, docking, restoration and graph capture passed. |
| Failure cases | Covered a stale edit during a native drag, invalid last batch item, duplicate request, oversized ID, ID above 2⁵³, command-like object name, unknown resource, external disk change, ungranted job, job cancellation and removal of a palette registration. |
| Staged Briar | The CLI-staged editor verified three projects. Moving the preview camera changed 580,129 pixels. F8 changed 579,321. Play changed 8,241 viewport pixels. Stop after 30 ticks restored an identical editor image. |
| Separation | Inspected existing Ninja link lines and PE imports of Engine.2D, Engine.3D, Engine.Mixed, Engine.Forest and Engine.Woodland. No editor or MCP dependency found. Players were unchanged and were not repackaged for this check. |

The full suite ran in the working checkout, which contained a pre-existing
local Grove edit. We repeated the protocol, inspector parity, live and
timing checks with Grove extracted from the tested revision. The screenshots
also use a clean copy. Tests only save disposable scenes.

## Native inspector response

Three alternating pairs of runs on the clean Grove scene at 1408 × 832.
Each run had eight warm-up edits and 100 measured edits. Each produced
131,914 changed viewport pixels in the unselected pose check. Times in
milliseconds start at inspector commit and end at successful Present.

| API | Run | p50 | p95 | p99 | Max |
| --- | ---: | ---: | ---: | ---: | ---: |
| Vulkan | 1 | 5.818 | 6.720 | 7.857 | 9.533 |
| D3D12 | 1 | 5.858 | 6.003 | 6.017 | 6.022 |
| Vulkan | 2 | 5.846 | 6.495 | 8.160 | 8.258 |
| D3D12 | 2 | 5.863 | 5.950 | 6.006 | 6.021 |
| Vulkan | 3 | 5.859 | 6.688 | 7.074 | 7.485 |
| D3D12 | 3 | 5.864 | 5.971 | 6.273 | 6.380 |

Three separate staged D3D12 Briar verifications measured preview through
offscreen GPU completion. Lit p95 was 11.0942, 7.9884 and 8.5254 ms.
Mesh view gave 5.4957, 5.5014 and 5.1325 ms, with 60 samples per view
per run. We retained the slower first result. Each run restored identical
pixels on stop. No timing here measures MCP round trips, display scanout
or physical input latency.

## Two configurations failed first

The initial machine configuration failed ten Vulkan cases on loader
initialisation with the `VK_LAYER_OWE_EXTMEM` overlay present. Excluding
that one overlay for the test process got past initialisation. Five windowed
cases then failed on the SDK 1.3.250.1 validation layer with 14 reports of
`VUID-vkDestroySemaphore-semaphore-01137`. The [backend's present fence
notes](../../../Packages/NGIN.Graphics.Backend.Vulkan/README.md#native-checks)
describe a tracking limitation consistent with these reports. Repeating
with the same application binary and Khronos 1.4.372 passed. We retained
validation and the failure expressions. This comparison alone cannot
establish the cause of every report. No system settings were changed.

## Reproduce the checks

Use a clean checkout. Select a current Khronos layer in the test shell
if necessary. We set `VK_LAYER_PATH` to a local directory containing the
1.4.372 layer manifest and DLL, and `VK_LOADER_LAYERS_DISABLE` to
`VK_LAYER_OWE_EXTMEM` for the affected host. Verify with `vulkaninfo --summary`.
Use the Windows SDK resource compiler from the developer environment.
Python 3.11 or newer must be present at configure time for both MCP tests.

```powershell
cmake -S Packages/NGIN.Editor -B build/editor-commands-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_EDITOR_BUILD_TESTS=ON
cmake --build build/editor-commands-win --target NGINEditorTests NGINInspectorTests
ctest --test-dir build/editor-commands-win -R '^Editor[.](Session|Inspector)$' --output-on-failure
cmake -S Tools/NGIN.Editor -B build/editor-win -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_EDITOR_WINDOW=ON -DNGIN_EDITOR_VALIDATION=ON
cmake --build build/editor-win
ctest --test-dir build/editor-win -R '^Editor[.]' --output-on-failure -V --timeout 100
$scene = 'Examples/Engine.Scene/content/grove.scene.json'
$pack = 'build/editor-win/content.ngap'
foreach ($run in 1,2,3) {
    foreach ($api in 'vulkan','d3d12') {
        .\build\editor-win\NGIN.Editor.exe "--$api" --scene $scene --pack $pack --verify-edit --validation
    }
}
python -I docs/journal/m51-grove.py build/repeat-m51-grove
```

The [Grove script](../../journal/m51-grove.py) expects the staged editor and
a new output directory. It saves the exchange and PPM captures. The journal
uses lossless PNG conversions. For the palette shot, use the staged Briar
preview and the same offscreen renderer.

```powershell
$provider = (Resolve-Path build/editor/provider/stage/plugins/Briar.Preview.dll).Path
.\build\editor\app\stage\bin\NGIN.Editor.exe --d3d12 --scene Examples/Engine.Forest/content/briar.scene.json --pack build/editor/briar/briar.ngap --preview-library $provider --palette view --capture build/m51-palette.ppm
```

## Boundaries for review

- These are automated protocol fixtures. Commercial assistants, physical
  operator trials and other machines remain untested. Live pairing is local
  to Windows. No WSL tests ran.
- The [native coverage check](../../../Tools/NGIN.Editor/tests/CommandTests.cpp)
  requires bindings for action enum entries. Pointer sampling, native window
  events and local approval remain host responsibilities. New direct UI
  writes still require review. The sample extension is compiled in. Dynamic
  binary plugin loading and persistent replay of command arguments remain open.
- The [tree trial](../../journal/m51-trees/README.md) is offline. Artist
  revisions, wind animation and engine import belong to the next asset review.
  The [M5 release checks](../ngin-engine-forest.md#m5-windows-review-candidate)
  remain open, including extra GPU validation and multi-vendor qualification.

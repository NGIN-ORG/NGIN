# Write a native editor extension

A specialized tool can own the controls an artist sees, the meaning of
a document, or both. Start with the smallest piece you need. The
[public C++23 SDK](../../Packages/NGIN.Editor/include/NGIN/Editor/Extension.hpp)
includes only a standard integer header. The host owns the native windows,
docks, command dispatcher and file transactions.

## Try the samples

From the checkout in a Windows x64 Visual Studio developer shell with
PowerShell 7, clang-cl and the native ngin CLI built in `build/dev`, run

```powershell
pwsh -File .\Tools\NGIN.Editor\Open-Extensions.ps1 -Workspace Effects
```

The [launcher](../../Tools/NGIN.Editor/Open-Extensions.ps1) stages the
editor, sample and its dependencies from authored projects. Run once for
each group below. Add `-NoBuild` to reuse those local builds.
The default API is D3D12. Use `-Api vulkan` for Vulkan.

| Workspace | What to try |
| --- | --- |
| `Effects` | Click Embers and press Space. Scrub, move the turquoise origin, change the rate, then try Flare in Emitter stack. Open Window → Effects → Glow envelope. Undo and redo from either view. |
| `Timeline` or `Stack` | After staging Effects, use `-NoBuild` to start with just one vendor's view. Save with Ctrl+S. Close and reopen with the other view. The change should survive. |
| `Materials` | Select a mesh in Assets. Adjust roughness in Surface mix, undo, reset, then compare the same mesh in the built-in tools. Try the asset context menu. |
| `Survey` | After staging Materials, use `-NoBuild`. Find Survey scene bounds with F1, the Survey toolbar button, the viewport context menu or Ctrl+Alt+M. |
| `Spline` | In Rowan Mere try At maple, Reset, North 9 m and Apply. Drag the projected handle or the map. Escape cancels. The stock Landscape workspace is disabled. |

The launcher copies sources only when missing. Each workspace keeps its
own scene and layout in `build/editor/extensions/work/<Workspace>`. The
three effects workspaces share `build/editor/extensions/work/embers.effect.json`.
These are review copies under build output. Copy work you want to keep
elsewhere before cleaning it. The launcher grants no remote access.

## Ship a command

[Survey](../../Examples/Editor.Bounds/Survey.cpp) is a complete example.
Its [project](../../Examples/Editor.Bounds/Survey.nginproj) builds one
plugin using the SDK library of the NGIN.Editor package. A separate build
system can use just the header. For an independent example see
[Embers](../../Examples/Editor.Effects/README.md).

1. Give the descriptor a unique owner such as `survey`. Name contributions
   inside that namespace, for example `survey.bounds`. Choose stable IDs.
   Use ASCII letters, digits, dot, underscore or hyphen, up to 96 bytes.
   Avoid leading, trailing or repeated dots.
2. Keep the descriptor and tables alive until shutdown. Export
   `NGIN_EDITOR_EXTENSION(descriptor)` once per DLL. A statically composed
   tool can pass the same descriptor to the host's linked list.
3. Declare dependencies by owner. Missing providers, cycles, duplicate
   IDs or incompatible descriptors reject the set. Startup follows dependency
   order and shutdown reverses it. A service is a versioned table. Consumers
   declare a dependency and request the exact version and minimum size.
   See the [curve service](../../Examples/Editor.Effects/Studio.hpp).
4. Describe each parameter and its type. Identifiers are decimal strings.
   The host reserves `requestId`, `document` and `revision`. Return a JSON
   object with `Writer::Set` and true on success. On failure return false
   with a diagnostic. Catch exceptions inside callbacks.
5. Declare placements using the command ID. Supported examples include
   `edit/Survey`, `window/Effects`, `toolbar`, `context/viewport`,
   `context/asset`, `context/object`, `context/panel` and corresponding
   `double/…` targets. Place `$object` or `$asset` inside a quoted JSON
   identifier to bind the target. Conflicting extension shortcuts report
   the conflict on use. F1 searches registered commands.

## Trust a build

Native DLLs run inside the editor with the user's permissions. Only approve
reviewed code. A hash checks the selected bytes. It cannot establish the
publisher or protect the host from a malicious extension. Use a matching
Windows x64 Release runtime, compiler and SDK. Restart to change the set.

```powershell
$ngin = '.\build\dev\Tools\NGIN.CLI\ngin.exe'
& $ngin stage --project Examples/Editor.Bounds/Survey.nginproj --configuration Release --output build/editor/extensions/Survey
if ($LASTEXITCODE) { throw 'Survey build failed' }
$dll = (Resolve-Path 'build/editor/extensions/Survey/stage/plugins/Survey.dll').Path
$approved = (Get-FileHash -LiteralPath $dll -Algorithm SHA256).Hash
& .\build\editor\app\stage\bin\NGIN.Editor.exe --d3d12 --extension $dll $approved --scene Examples/Engine.Scene/content/grove.scene.json --pack build/players/Engine.3D/actions/generated/content.ngap
```

This example assumes the editor and Engine.3D were staged above. It opens
the original scene. For everyday trials use the launcher with its copies.
For distribution obtain the approved hash separately. The sample launcher
records the selected local build and reuses that digest on `-NoBuild`.

Repeat `--extension ABSOLUTE_DLL SHA256` for each approved binary. Discovery
is explicit. The host accepts up to 64 extensions and checks canonical paths,
file type, size and digest before loading. Native loading can run DLL
initializers before the descriptor query. Only system dependencies are
searched by the Windows loader for this path. Use services for inter-plugin
calls. The SDK build check is a compatibility guard, with no cross-compiler
ABI guarantee.

## Supply a workspace

- Each non-overlay `View` supplies its own event handler. `Open` requests
  initial display. `Inspector` chooses the inspector dock. `Continuous`
  requests animation while visible. `Overlay` draws over the scene.
  A type of `mesh` or `object` follows the current selection. A document
  type follows its open provider. A blank type is always applicable.
- The host registers a local `<view-id>.open` command with optional
  `instance` and `resource` strings. `--open-view VIEW_ID` selects a view
  at startup. The version 3 desktop stores stable view, instance and resource
  keys, reads legacy versions 1 and 2, and allows 256 dynamic entries.
  A missing view leaves a placeholder. Explicitly requesting an unavailable
  provider at startup fails with a diagnostic.
- Frames, calls and UTF-8 string pointers are borrowed. Copy data needed
  beyond the callback. `Read` returns JSON until the next read. `field`
  returns a raw JSON token using slash-separated keys and array indices.
  Inspect values before conversion. `Invoke` routes edits through the command
  registry. It is unavailable during Paint and Close.
- Use canvas-local coordinates for rectangles, lines, labels, projected
  handles and terrain picks. Check the return of projection and pick
  callbacks. Cancel captured gestures when the host sends Cancel.
  Keep a draft separate from committed data. Use the existing
  [landscape commands](ngin-editor-world.md#automate-the-same-changes)
  for NGIN terrain. See [Route](../../Examples/Editor.Spline/Route.cpp).
- For a custom preview, submit tightly packed top-down RGBA8 rows with
  `image`. The host copies them during paint. Stay within the view, at
  most 1024 per dimension and 1,048,576 pixels total per canvas paint.
  Provide a fallback if the host declines. For a mesh use `swatch` as
  [Fieldcraft](../../Examples/Editor.Material/Material.cpp) does.
  Extensions receive no raw GPU device or swapchain.

## Share a document

Repeat `--document TYPE ABSOLUTE_FILE` to open up to eight distinct custom
JSON documents in a scene session. Two paths resolving to the same file
share an open target and its history. Opening the same file through a
different codec is rejected. A codec declares a version,
validator and optional in-memory cook. The file must contain an object with
a matching numeric `version` and fit in 128 KiB. Unsupported versions fail
before editing. Keep separate file upgrades explicit.

| Operation | Contract |
| --- | --- |
| `document.list` | List open files by name, type, target, revision, dirty and preview state. |
| `Mode::Read` | Query state without mutation. |
| `Mode::Preview` | Return a complete proposed source object. The host validates it and supplies before and after values. |
| `document.commit` and `document.cancel` | Commit one history step or release the draft. The remote preview owner holds a time-limited lease. |
| `document.undo` and `document.redo` | Navigate up to 64 history entries independently of scene and recipe edits. |
| `document.state` | Inspect source, dirty, preview, recovery and history flags. |
| `document.save` | Check the disk baseline and publish through a temporary file. Resolve outstanding drafts first. |
| `document.recover` and `document.discard` | Resolve a prior `.ngin-recover` checkpoint explicitly. Recovery requires the same source baseline. Discard drops local changes. |
| `document.cook` | Return a validated program in memory. An independent runtime must understand that program. |
| `Mode::Local` | Presentation controls such as time scrubbing and window actions stay local. |

The matching SDK revision is `0x00010003`. Rebuild extensions after
upgrading. A typed `Frame` receives its source, opaque `target` and
`revision`. Cache presentation state by target and view instance.
`Frame.Read` and `Frame.Invoke` inherit the bound target. The SDK
`Call` also carries the target and revision. A view cannot redirect a
typed invocation to another document. Use `SDK::Open` or
`--open-view VIEW_ID` to bring up matching tabs. A docked inspector
with the same document type and instance follows the selected document
within its visible tab group. A detached inspector stays independent.

Every file owns its saved baseline, draft, history, disk checkpoint
and recovery decision. A committed source stays open when the last
view closes. The session close prompt saves or discards all dirty
extension files individually. This operation has no cross-file rollback.
A new open after retirement gets a different target, even for the same
path. The host rejects a cook completion with a stale target or revision.
The codec itself still runs synchronously. A tool with background work
must copy its inputs and compare both identities before displaying it.

The focused typed view selects the history for toolbar and keyboard edits.
A mesh inspector uses the existing `material.*` and `assets.*` commands.
Material parsing, validation and cooking are available through
[NGIN.Assets](../../Packages/NGIN.Assets/include/NGIN/Assets/Recipes.hpp).

## Expose semantic commands to an agent

Use [the editor command guide](ngin-editor-automation.md) for pairing,
write context and grants. To start a private editor, pass the DLL and
document arguments to `mcp.py`, then opt into `--expose-extensions`.
For an already running live editor the host makes those choices at launch.
An attached client cannot load code. Grant edit and save separately.
Use `editor.commands` to discover only permitted commands. When the result
has `nextOffset`, send it as `offset` with the returned `generation`.
Restart discovery on a stale generation. Use the advertised `previewCancel`
on cancellation. No plugin-specific branch is required in the bridge.

With several open extension files, inspect `document.list` before using a
typed command. Pass `target` in the arguments of every typed query. Include
`baseRevision` from the chosen entry's decimal string `revision` on writes.
Keep the usual session `document`, `revision` and `requestId` at the top
level of the native request. Every successful typed reply carries the
new `target` and `baseRevision` at its top level for the next operation.
One open file allows implicit addressing. An explicit target always
requires its revision on a remote write.

Remote drafts expire independently after 60 seconds. A new preview of
the same document by its owner renews that lease. Different clients
can hold drafts on different files. The session revision may still change
between calls. Reinspect before retrying a conflict. Disconnect cancels
only that client's drafts. See [the MCP example](../../Tools/NGIN.Editor/docs/mcp.md#multiple-extension-documents).

See the [Windows review](../plans/measurements/m910-review.md) for the
reproduction commands, test scope and remaining limitations.

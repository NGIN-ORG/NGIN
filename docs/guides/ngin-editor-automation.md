# Drive the editor through commands

Use **F1** or **Ctrl+Shift+P** in the [native editor](../../Tools/NGIN.Editor/README.md).
Start typing a label or command ID. Arrow keys move through the results.
Enter runs the highlighted command and Escape closes the palette. Search
exposes unavailable actions and explains why they are disabled. The palette
runs commands with defaults. Supply structured arguments through the host
for operations that require specific targets.

![View commands over Briar](../journal/m51-palette.png)

## Choose a host

- A normal launch accepts local input only. Press F1 to explore the registry.
- For a headless client, start the editor executable with `--commands`,
  `--scene` and `--pack`. It opens the document and constructs the controller
  without creating a graphics device or a window. The executable still links
  the editor's graphics backends. The standalone player does not link the editor.
- For a paired Windows session, use a fresh, private 128-bit identifier for
  each launch. In a trusted local PowerShell session with an already staged
  editor, run the following. Omit `-NoBuild` on first use.

```powershell
$session = python -I -c "import secrets; print(secrets.token_hex(16))"
.\Tools\NGIN.Editor\Open-Editor.ps1 -NoBuild -Api d3d12 -CommandSession $session -Grant edit
```

Connect a local [MCP client](../../Tools/NGIN.Editor/docs/mcp.md) using the
same private value. The editor accepts up to four local named-pipe clients.
The footer shows when pairing is enabled. **Ctrl+Shift+F12** or **Disconnect
all paired clients** closes the channel until a new launch. A disconnected
agent loses any pending preview. Completed edits stay in the document. Stop
an already launched job separately.

Only share the session with trusted processes on this computer. The token can
appear in process arguments. Keep it out of settings under source control.
The live host applies the same grants to anyone holding that token. Default
access is read-only. Add only the needed grants with `-Grant edit,save` or
the individual native flags. Writing files, destructive commands and executing
trusted project jobs are separate capabilities. An edit grant includes undo,
redo and reversible changes to the open document. It can affect other people's
unsaved work. Use a copy when experimenting.

## Try a read-only query

After building the [standalone editor tests](../../Tools/NGIN.Editor/CMakeLists.txt)
on Windows, run from the repository root in PowerShell.

```powershell
@(
    '{"command":"editor.state","arguments":{}}'
    '{"command":"scene.list","arguments":{"mesh":"102","limit":5}}'
    '{"command":"example.bounds","arguments":{}}'
) | .\build\editor-win\NGIN.Editor.exe --commands --scene Examples/Engine.Scene/content/grove.scene.json --pack build/editor-win/content.ngap
```

Send one UTF-8 JSON object per line. Each response contains `ok`, `document`,
`revision` and either `result` or an `error` with a code and message. Keep
one request in flight per connection. Requests are limited to 64 KiB and
responses to 1 MiB. Use `editor.commands` to discover the current command
IDs, labels, versions, required grants, availability, reasons and argument
schemas. IDs are decimal strings, including those larger than 2⁵³. Read
operations still require an `arguments` object.

| Useful operations | What to check |
| --- | --- |
| `editor.state`, `editor.history`, `project.list` | Selection, dirty flag, active document, play tick, recent operation outcomes and trusted projects |
| `scene.list`, `scene.inspect`, `assets.list`, `assets.uses` | Resolve targets by identity, inspect transforms and follow references |
| `material.inspect`, `material.set`, `material.graph`, `mesh.inspect`, `mesh.collision`, `mesh.query` | [Edit a material graph or collision recipe](ngin-editor-assets.md) and query the effective mesh |
| `assets.status`, `assets.undo`, `assets.redo`, `assets.save`, `assets.bake` | Inspect independent recipe history, save recipes or bake new pack and collision files beside the scene |
| `scene.edit.preview`, `scene.edit.diff`, `scene.edit.commit`, `scene.edit.cancel` | Inspect the [grouped transform and tint workflow](ngin-editor-commands.md#drive-a-scene-through-the-editor) |
| `window.list`, `window.dock`, `window.resize`, `view.setCamera` | Discover panel and split identities, then arrange a view |
| `view.capture`, `view.diagnostics` | Capture the cooked graph, or read the current viewport provider and its counters after rendering. |
| `view.events` | Read grouped messages. Filter with `minimum` of `info`, `warn` or `error` and an optional `subsystem` such as `asset`, `shader`, `job`, `preview` or `graphics`. |
| `view.report` | With the save grant and a write envelope, export a [local issue report](../../Examples/Engine.Meadow/README.md#frame-times-and-issue-reports). The caller cannot select its path. |
| `view.weather`, `view.setWeather` | Read or patch [lighting and weather](../../Examples/Engine.Meadow/README.md#river-tarn) in a supporting live preview. Changes require the edit grant. |
| `view.weather.day`, `view.weather.sunset`, `view.weather.rain` | Apply the same full presets as **Weather** in the F1 palette. Day restores the defaults. |
| `view.reloadShaders` | Request a rebuild of the lighting shader configured at launch with `--shader-path`. Requires a live watcher and the jobs grant. The native shortcut is Ctrl+Shift+F5. |
| `play.toggle`, `play.pause`, `play.step` | In a headless host, explicitly step simulation. In a window, pause before checking exact ticks. |
| `play.simulate` | With edit access, run 1–120 ticks of held input and leave play paused. Returns tick, camera eye, project callback availability and status. |
| `project.job`, `project.status`, `project.cancel` | Observe the latest supervised task. Cancel by job ID. Only a configured project host can launch work. |

For [Alder Reach](../../Examples/Engine.Meadow/README.md), pair with the
live Meadow editor and wait for `editor.state` to report `projectPlay`
as true. Send `play.simulate` with `{"ticks":120,"keys":"W"}` using the
write envelope below. The first call starts play. Use any combination
of uppercase A through Z and digits 0 through 9. A literal space sends
the Space key. Use an empty string to release all keys. For example,
`{"ticks":1,"keys":" "}` toggles the selected After Hours lamp.
The first tick sees key presses and the remaining ticks see held input.
These inputs stay inside the simulation. Inspect the returned tick and use a fresh
revision on each call. See [the full route](../../Examples/Engine.Meadow/tests/Parity.py).
Without a loaded provider, including in the standalone command host,
this command runs the generic play world.

In the lit Meadow view, try `view.weather.sunset` followed by
`view.setWeather` with `{"wetness":0.75,"quality":2}`. Read the complete
state with `view.weather`. A patch replaces only the supplied fields.
All fields must validate before anything changes. These are session
settings. They leave the scene, save state and undo history alone.

## Inspect exposure

Read `view.exposure` with empty arguments. If `available` is true,
the lit preview supports these temporary controls. Each write needs
the edit grant and the [write envelope](#guard-a-change).

| Command | Arguments | Effect |
| --- | --- | --- |
| `view.freezeExposure` | `{"frozen":true}` | Hold the current adapted exposure. Send `false` to resume adaptation. |
| `view.postDebug` | `{"mode":"histogram"}` | Choose `histogram`, `falseColor`, `calibration` or `none` for the normal image. |

Read `view.exposure` again to confirm `frozen` and `mode`. Opening a scene
clears these preview controls. They leave the scene file and undo history
unchanged. Use the [scene commands](ngin-editor-commands.md#scene-post-processing)
to save tone mapping, exposure and grading.

## Inspect local lights

The [light commands](ngin-editor-commands.md#lights-and-circuits) work
headlessly and in the native editor. The following preview commands need
a lit provider. Use empty arguments unless specified, stop play first and grant edit access
for writes. The [interior and Basin test](../../Tools/NGIN.Editor/tests/Rendering.py)
and [After Hours test](../../Tools/NGIN.Editor/tests/AfterHours.py) show
the complete live sequence.

| Command | Effect |
| --- | --- |
| `view.rendering` | Read the selected cache and sampling, e.g. `{"indirect":"probes","aa":"spatial"}`. |
| `view.indirect.surface`, `view.indirect.probes` | Select a cache, return to lit view and show its contribution. |
| `view.indirect.hybrid` | Combine probes with surface detail in Sponza or the chapel. |
| `view.indirect.ddgi`, `view.indirect.splitrc` | Try scrolling irradiance fields or Split RC in Sponza. |
| `view.surface`, `view.surface.controls` | Read the active [Surface model and settings](ngin-scene.md#optional-render-profile) or toggle its controls in the Lights panel. Select Surface first. |
| `view.surface.original`, `view.surface.spatial`, `view.surface.stable` | Choose the patch filter. Spatial AA has a separate control. |
| `view.surface.rays.2`, `.4`, `.8` | Choose a base patch ray count. Each suffix replaces the last component of the first command. |
| `view.surface.history.32`, `.64`, `.96` | Limit the patch history in frames. |
| `view.surface.live`, `view.surface.settle` | Use normal history or add averaging on stationary architectural surfaces. |
| `view.surface.batches.4`, `.8`, `.32` | Choose the angular batch count for the surface atlas. |
| `view.surface.slices.1`, `.8`, `.16` | Spread each additional atlas batch across this many frames. |
| `view.aa.off`, `view.aa.spatial`, `view.aa.quality`, `view.aa.ssaa` | Choose native, native with edge filtering, 150% or 200% rendering. |
| `view.shadows` | Read the local shadow policy, face size and light budget. |
| `view.shadow.coverage`, `view.shadow.resolution` | Prioritize light count or map resolution within the atlas budget. |
| `view.shadow.512`, `view.shadow.1024`, `view.shadow.2048` | Request the face size in pixels. |
| `view.shadow.budget` | Pass `{"lights":32}` for up to 32 shadowed lights. Valid counts range from 0 to 512. |
| `scene.applyRendering` | Write the indirect method, active Surface settings, AA and shadow choices to the scene in one undoable edit. |
| `scene.resetRendering` | Remove the scene override and return to project defaults. |
| `view.gi.direct`, `view.gi.surface` | Compare direct light with the selected cache enabled. Read the comparison mode using `view.gi`. |

Sponza, the chapel and After Hours start in `view.gi` mode `surface`.
That mode uses the selected GI provider, including probes. Use both queries
to distinguish a direct comparison from the provider that will be restored.
Basin starts with ambient sky. Only sampling is switchable on the small
playable Meadow course. Preview choices are transient until applied.
Save after applying or resetting the rendering profile. The direct-only
comparison remains a view setting. Unsupported methods report a disabled
reason in the command catalogue.
See the [shared rendering guide](ngin-render-pipeline.md) for player controls.

## Inspect a streamed world

Add `-Scene Basin` to the paired launch above to open
[Alder Basin](ngin-editor-workspace.md#explore-alder-basin). These commands
need the live provider. Stop play and use the lit viewport for navigation.
Each write uses the edit grant and the [write envelope](#guard-a-change).
With MCP, pass the document, revision and request ID alongside the tool
arguments as in the [live test](../../Tools/NGIN.Editor/tests/Basin.py).

| Command | Arguments | Effect |
| --- | --- | --- |
| `view.stream` | `{}` | Read current and pinned eye positions, overlay index and the last draw's streaming counters. |
| `view.pin` | `{}` | Retain a second camera for tile selection. A new pin replaces the previous one. |
| `view.teleport` | `{"x":-72,"z":88}` | Place the eye 1.62 m above terrain or water. Optional `y` is an absolute altitude. Optional `yaw` and `pitch` use the camera track's radians. |
| `view.swap`, `view.unpin` | `{}` | Exchange the active and pinned cameras or release the pin. |
| `view.nextKey` | `{}` | Seek the next authored camera key, wrapping to the first after the last. |
| `view.overlay` | `{"index":2}` | Select lit (0), LOD (1), blend (2), projected error (3) or normals (4) in Basin. Providers with `supportsSunViews` also offer raw sun visibility (5) and cascades (6). |
| `view.gi` | `{}` | Read the selected lighting mode, initially `{"mode":"ambient"}`. |
| `view.gi.surface`, `view.gi.ambient` | `{}` | Compare the selected GI provider with ambient sky. |
| `view.shadows` | Read the local shadow policy, face size and light budget. |
| `view.shadow.coverage`, `view.shadow.resolution` | Prioritize light count or map resolution within the atlas budget. |
| `view.shadow.512`, `view.shadow.1024`, `view.shadow.2048` | Request the face size in pixels. |
| `view.shadow.budget` | Pass `{"lights":32}` for up to 32 shadowed lights. Valid counts range from 0 to 512. |
| `scene.applyRendering` | Write the indirect method, AA and shadow choices to the scene in one undoable edit. |
| `scene.resetRendering` | Remove the scene override and return to project defaults. |
| `view.gi.direct`, `view.gi.indirect`, `view.gi.patches` | `{}` | Inspect direct illumination, indirect illumination or cache patches. Patches require the surface provider. |

In the native editor press **F1** and type **GI** for the same commands.
Choosing a lighting mode clears the tile overlay so the next draw shows
the result. You can inspect LOD or normals and return to overlay 0 without
losing the selected lighting mode. The choice is transient. Opening a scene
resets it and leaves the document and undo history unchanged. Rebuild the
editor and preview modules together for private preview ABI version 16.

Basin accepts X within ±1536 m and Z within ±2560 m. Teleport uses the
eye position. The general `view.setCamera` command uses the orbit focus.
Check `view.stream` again after a draw to see tile requests progress.
`levels` counts selected pages from finest to coarsest before visibility
culling. A parent can cover an area while finer tiles load (`fallback`)
or participate in a blend (`transitions`). `residentBytes` describes the
current tile data. `peakBytes` and cumulative `uploadedBytes` describe
the lifetime of this streaming context.

For a lit Meadow preview, `view.diagnostics` reports the latest submitted
geometry draw count, triangles, upload bytes, CPU time in milliseconds,
resident memory and queued pages. `gpuAge` counts frames since the last
complete set of GPU timestamps. Each pass has a queue index and a duration
in microseconds. A null value means unavailable. `gpuUs` sums measured
lists. The time to rebuild tiles before those lists is included in
`cpuMs`. `revision` counts changes to the streamed recipe within this
preview. `editPresentMs` measures acceptance to a successful Present of the
changed recipe. Use `scene.landscape.list` to discover limits before
painting. The command remains readable when the provider disables writes.

To try the Windows integration test after staging, run
`python -I Tools/NGIN.Editor/tests/Basin.py d3d12` from the repository root.
It saves edits to a temporary copy. Replace `d3d12` with `vulkan` for Vulkan.

## Guard a change

On the same connection, read `editor.state` before writing. Copy its document
and revision strings into the request, use a new request ID and supply the
command's typed arguments. For example, an edit-enabled host accepts this
shape after replacing the two placeholders with the observed values.

```json
{
  "command": "scene.edit.preview",
  "document": "<document>",
  "revision": "<revision>",
  "requestId": "move-west-pine-1",
  "arguments": {"edits":[{"id":"3","translate":[1,0,0],"space":"parent"}]}
}
```

Inspect the returned diff. A second client can read `scene.edit.diff`. The
owner can commit or cancel using the preview response's revision and a fresh
request ID. The person at the keyboard can press **Enter** to accept or
**Escape** to cancel. A preview expires after 60 seconds when the host polls
or next receives a command. An invalid batch leaves the previous poses and
undo history intact. A commit creates at most one undo step. Saving requires
a separate `scene.save` with save authority and the session's on-disk checks.

A stale revision, a different document or a conflicting writer requires a
fresh inspection. Do not retry a conflict with an updated revision without
review. For a lost response on the same connection, the last 64 successful
writes are deduplicated by client and request ID with byte-identical input.
After a restart, reconnect or eviction, inspect actual state before deciding
what to repeat. The in-memory history is a bounded diagnostic log. It stores
operation outcomes without private argument payloads and cannot restore a file.

## Add an extension

Use the [public SDK and examples](ngin-editor-extensions.md) for a
separately built tool. [Survey](../../Examples/Editor.Bounds/Survey.cpp)
implements the same query as the [linked example](../../Tools/NGIN.Editor/src/BoundsExtension.cpp).
Both use the host command registry. A private MCP server accepts repeatable
`--extension ABSOLUTE_DLL SHA256` pairs and one `--document TYPE ABSOLUTE_FILE`
at launch. Extension discovery and execution also require
`--expose-extensions`. Select write grants separately. Code loading stays
outside the tool catalog.

The native `editor.commands` reply can include `nextOffset`. Continue with
that value as `offset` and the page's `generation`. A stale generation
requires fresh discovery. The bridge handles paging and uses the advertised
`previewCancel` command for custom previews.

The [coverage test](../../Tools/NGIN.Editor/tests/CommandTests.cpp) requires
a binding for every native action. Keep input sampling in the controller,
and make the resulting operation available by explicit values. For example,
the viewport drag and remote pose preview use the same document transaction
and undo history. OS window events, pointer tracking and local approval or
revocation controls stay with the native host.

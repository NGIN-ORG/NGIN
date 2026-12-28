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
| `view.capture`, `view.diagnostics` | Request frame graph inspection and read graph and pass metrics after rendering |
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
of uppercase WASDEJ or an empty string to release the keys. These inputs
stay inside the simulation. Inspect the returned tick and use a fresh
revision on each call. See [the full route](../../Examples/Engine.Meadow/tests/Parity.py).
Without a loaded provider, including in the standalone command host,
this command runs the generic play world.

In the lit Meadow view, try `view.weather.sunset` followed by
`view.setWeather` with `{"wetness":0.75,"quality":2}`. Read the complete
state with `view.weather`. A patch replaces only the supplied fields.
All fields must validate before anything changes. These are session
settings. They leave the scene, save state and undo history alone.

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

Follow [BoundsExtension.cpp](../../Tools/NGIN.Editor/src/BoundsExtension.cpp)
and [Commands.hpp](../../Tools/NGIN.Editor/src/Commands.hpp). Register on the
editor thread with a unique, namespaced ID. Declare permissions, descriptions
and argument types, validate before mutation and return a JSON object.
Ordinary commands and extensions use the same registry. Re-query discovery
after changing registrations. The palette checks the ID again at invocation.
The example is linked into the editor at build time. There is no binary plugin
ABI or arbitrary code-loading tool.

The [coverage test](../../Tools/NGIN.Editor/tests/CommandTests.cpp) requires
a binding for every native action. Keep input sampling in the controller,
and make the resulting operation available by explicit values. For example,
the viewport drag and remote pose preview use the same document transaction
and undo history. OS window events, pointer tracking and local approval or
revocation controls stay with the native host.

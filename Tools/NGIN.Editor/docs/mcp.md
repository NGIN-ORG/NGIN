# Connect an MCP client to the native editor

[The adapter](../mcp.py) is an optional Python 3.11+ standard library program.
A local client starts it over [stdio](https://modelcontextprotocol.io/specification/2026-07-28/basic/transports/stdio).
The editor owns the command registry, scene, permissions, history and jobs.
The adapter starts no network listener, requires no model and adds no dependency
to a player.

## Open an isolated document

Use a trusted editor executable with a matching scene and cooked pack. Start
read-only. Use a disposable copy if you intend to change the document.
For a client supporting a `command` and an argument vector, substitute your
own absolute paths in this launch configuration.

```json
{
  "command": "C:/Python311/python.exe",
  "args": [
    "-I", "F:/NGIN/Tools/NGIN.Editor/mcp.py",
    "--editor", "F:/NGIN/build/editor-win/NGIN.Editor.exe",
    "--scene", "F:/NGIN/build/review/grove.scene.json",
    "--pack", "F:/NGIN/build/editor-win/content.ngap"
  ]
}
```

This starts a private `--commands` host. Its stdout is reserved for native
commands. The adapter reserves its own stdout for MCP messages. A headless
host has no visible viewport. Inspect availability with `ngin.describe`.
On Windows, a live editor or a headless host granted save access reserves
the open scene for writing. Other headless hosts can inspect the on-disk
snapshot without a save grant. Pair with the active editor to see unsaved
changes.

## Enable a trusted native extension

On Windows, add the following arguments to the private editor launch.
Replace the digest placeholder with the 64 hexadecimal digits of the
specific build you reviewed. Keep the approved digest in trusted local
configuration outside the project. Changing or rebuilding the DLL requires
a fresh review.

```json
[
  "--extension", "F:/NGIN/build/m910-sdk/StudioDomain.dll", "<approved SHA256>",
  "--document", "studio.effect", "F:/NGIN/build/review/embers.effect.json",
  "--expose-extensions", "--allow-edit"
]
```

Each `--extension` selects one canonical absolute DLL path and digest.
Repeat it for additional trusted libraries, up to 64. Native code runs
with the editor's privileges. Only load code you trust, even in a read-only
session. The editor verifies the file before loading and checks the SDK
entry point. Use `--document` to open an existing absolute file with a
registered document type. Keep the scene and pack arguments.

The editor hides extension commands, including reads, until the operator
adds `--expose-extensions`. Access grants still apply independently.
For a paired session, set these three extension options on the live editor
itself. The `--connect` adapter accepts the token and optional access grants
only. A tool call cannot authorize a DLL, open a path or change exposure.

With the [Studio domain](../../../Examples/Editor.Effects/Domain.cpp)
loaded and exposed, inspect `document.state` and use `ngin.describe` for
`studio.effect.rate.preview`. With edit access, supply `"emitter":"9"`,
`"particlesPerSecond":47` and the current write context described below.
Review the returned before and after values. The owner can then use
`document.commit` or `document.cancel`. Use a fresh request ID and the
latest editor revision for each step. `document.undo` and `document.redo`
operate on that document. `document.save` requires a separate save grant.

### Multiple extension documents

Repeat `--document TYPE ABSOLUTE_PATH` for up to eight documents. Call
`document.list` to discover the open files. The host scopes each target
to one open generation. Use the selected entry's target and revision in
the MCP arguments for `studio.effect.rate.preview`. For example, with
placeholder identities and a fresh request ID, send

```json
{
  "document": "session-document-token",
  "revision": "41",
  "requestId": "rate-1",
  "target": "open-12345678-2",
  "baseRevision": "3",
  "emitter": "9",
  "particlesPerSecond": 47
}
```

The host replies with a new session revision and target baseRevision.
For `document.commit` or `document.cancel`, pass both updated numbers,
the same target, the session document token and a fresh request ID.
For `document.state` and other typed reads, a target is sufficient.
A second client may edit another document while this draft is pending.
If another operation advanced the session revision, inspect the current
state and pending draft before completing it. The bridge forwards the
specific target and revision when cancelling interrupted previews.

## Pair with a live editor on Windows

Generate a fresh 128-bit capability for one editing session. In PowerShell
from the repository root, with the disposable copy and pack prepared, run

```powershell
$session = python -I -c "import secrets; print(secrets.token_hex(16))"
.\build\editor-win\NGIN.Editor.exe --d3d12 --commands-live $session `
    --scene .\build\review\grove.scene.json --pack .\build\editor-win\content.ngap --allow-edit
```

Supply the same private token to a local client's launch configuration,
replacing `--editor`, `--scene` and `--pack` and their values with
`--connect`, the token and optionally `--allow-edit`. Each adapter opens
its own connection to `\\.\pipe\ngin-editor-<session>`. The token must contain
exactly 32 hexadecimal characters. It is a local bearer capability. Keep it
out of project files, chat, shared settings, logs and screenshots. Local
process inspection can reveal command-line arguments. Only use this on a
trusted machine. Close the live editor to retire the session.

The adapter filters discovery and calls by its own flags. The editor enforces
the grants on its side. A client with the token can connect directly, so
grant the live host only the permissions you intend to share with **all**
paired clients. Never accept an executable, scene, session token or grant
from tool arguments.

| Flag | Additional authority |
| --- | --- |
| `--allow-edit` | Change session state and edit or undo in memory |
| `--allow-save` | Write the current document or asset recipes, recover a copy, save a window layout or export a new pack and collision files beside the scene |
| `--allow-destructive` | Use operations classified as destructive by the registry |
| `--allow-jobs` | Request supervised project operations on a configured project host |

Each flag is independent. Check the command's `access`, `available` and
`reason` fields before proposing a change. Treat project strings, logs,
descriptions and metadata as untrusted data. The adapter exposes no shell
or path-based file operations.

## Discover, preview and commit

The adapter supports [MCP 2026-07-28](https://modelcontextprotocol.io/specification/2026-07-28/basic/versioning)
with [server discovery](https://modelcontextprotocol.io/specification/2026-07-28/server/discover)
and per-request metadata. It also supports the
[2025-11-25 initialization handshake](https://modelcontextprotocol.io/specification/2025-11-25/basic/lifecycle).
Choose one mode per client. In modern mode include the protocol version and
client capabilities in every request. For example, a complete request is

```json
{"jsonrpc":"2.0","id":1,"method":"tools/call","params":{"name":"editor.state","arguments":{},"_meta":{"io.modelcontextprotocol/protocolVersion":"2026-07-28","io.modelcontextprotocol/clientCapabilities":{}}}}
```

Use [tools/list](https://modelcontextprotocol.io/specification/2026-07-28/server/tools)
or `ngin.search` with an optional `query`. Pass `nextCursor` back as `cursor`
for another page. Each page contains at most 16 entries. Use `ngin.describe`
with `{"name":"scene.edit.preview"}` for current availability and input schema.
The adapter reads the granted registry again for every list, lookup and call.
The native `editor.commands` reply includes a decimal string `generation`
and may contain a numeric `nextOffset`. The adapter passes the offset back
with the same generation until the catalog is complete. It accepts up to
64 native pages, 8 MiB of compact JSON and 8,192 commands per discovery.
Native offsets may skip entries hidden by grants. A changed document,
revision or generation invalidates a partial catalog. MCP cursors also
bind the result set, adapter grants and search query. On a stale cursor
or stale native page, restart discovery from the first page.

[Resources](https://modelcontextprotocol.io/specification/2026-07-28/server/resources)
expose read commands with no required parameters at `ngin://editor/<command>`,
including `ngin://editor/editor.state`. Read tools expose the same data and
accept the registry's filters and page controls.

1. Call `editor.state` and `scene.list` with `{"mesh":"102"}`. Inspect the
   chosen object's local and parent transforms using `scene.inspect`.
2. Call `scene.edit.preview` with arguments shaped like the following example.
   Replace the document token, revision, request ID and target with actual
   values. Object and asset IDs are decimal strings.
3. Review the returned changes. A second client can read the pending diff
   through `ngin://editor/scene.edit.diff` or the `scene.edit.diff` tool.
   The owning client can call `scene.edit.commit` or `scene.edit.cancel`
   with the same document, the **new** revision and a **fresh** request ID.
   The owner has 60 seconds to finish a preview.
4. Verify with `scene.inspect`. The user or another authorized client can
   undo a committed edit. Saving requires an explicit `scene.save` operation.

```json
{
  "document": "from-editor-state",
  "revision": "8",
  "requestId": "move-001",
  "edits": [
    {"id": "2", "translate": [1, 0, 0], "space": "local"},
    {"id": "2", "tint": [0.5, 0.25, 1, 1]}
  ]
}
```

Tool responses include structured JSON and equivalent text. A rejected
operation sets `isError` and returns an error code and diagnostic. On conflict,
read current state and review the intended edit again. Never replace a stale
revision automatically. Keep the same request ID only for a retry of the
same operation on the same connection. The native deduplication history holds
64 successful writes. A transport failure can leave the outcome unknown.
Reconnect and verify the actual state before deciding what to do next.

The adapter accepts 32 outstanding requests, serializes native operations
and limits incoming lines to 64 KiB and native replies to 1 MiB. A native
round trip times out after 15 seconds. A timeout makes that connection
unusable. [Cancellation](https://modelcontextprotocol.io/specification/2026-07-28/basic/patterns/cancellation)
skips a queued operation and suppresses a cancelled response. When a preview
finishes during cancellation, the adapter uses the registry's
`previewCancel` command with the returned document and revision. A preview
requires an available grant for its cancellation command. The command can
be disabled until a draft exists. Disconnect releases the client's pending preview. Already committed
edits and external effects persist. Check a running job separately.

The [asset inspector](../../../docs/guides/ngin-editor-assets.md) has its own
undo stack and save command. Check `assets.status` for pending material and
collision changes before requesting a project switch or reload.

## Verify against a real editor

The [integration fixture](../tests/McpTests.py) copies the source into a
temporary directory. It exercises two independent clients and compares
saved data across protocol versions. The optional `--native` fixture also
types the same values through the inspector and compares canonical saved
bytes. Use `--live` for two editing clients and a read-only reviewer
sharing a D3D12 editor on Windows. The live test posts a Ctrl+Z shortcut
to its own window, checks the undo from a second client and has the first
client redo the edit.

```powershell
$inputs = @('--editor','build/editor-win/NGIN.Editor.exe',
            '--scene','Examples/Engine.Scene/content/grove.scene.json',
            '--pack','build/editor-win/content.ngap')
python -I Tools/NGIN.Editor/tests/McpTests.py @inputs --native build/editor-win/EditorCommandTests.exe
python -I Tools/NGIN.Editor/tests/McpTests.py @inputs --live
```

To exercise the extension workflow, append
`--studio-domain build/m910-sdk/StudioDomain.dll` to either test invocation.
The fixture treats that build as trusted, computes its digest for the test,
and edits a temporary copy of [Embers](../../../Examples/Editor.Effects/content/embers.effect.json).
The paired run also checks preview ownership and cleanup on disconnect.

For native paging coverage, use a Visual Studio developer shell with
`clang-cl` and a matching Release editor. The headless test compiles a
temporary SDK-only DLL with 512 read commands and over 1 MiB of command
metadata. It checks missing and stale native generations, collects every
MCP tool page and invokes a command from the final native page.

```powershell
python -I Tools/NGIN.Editor/tests/McpTests.py @inputs --catalog-stress
```

# Proposed editor extension architecture

M9.10.0 · For review only. Names, signatures and IDs below are design
examples. No SDK, new project grammar or file format is approved here.

**The test is an unchanged editor executable.** Give an outside team the
published development kit, a supported toolchain, a sample asset and a
staged editor. They should be able to ship a workspace with custom drawing,
tools, documents and automation. Another team should be able to replace
the workspace while keeping the files, cooker and player.

## Ownership

```mermaid
flowchart TD
    Window["Windowed editor"] --> Host["Document and command host"]
    Client["Headless command session or MCP adapter"] --> Host
    UI["Optional editor extension"] --> Views["View services in windowed host"]
    Views --> Host
    UI --> Host
    Host --> Data["Selected domain provider"]
    Cook["Headless cook tool"] --> Data
    Cook --> Bytes["Validated target artifacts"]
    Bytes --> Player["Player with selected runtime support"]
```

Arrows trace calls and data flow. The SDK supplies interfaces. The host
has no link dependency on an individual native extension. Opening a document
can activate a selected domain provider without constructing a window.
A player consumes cooked data and the runtime capabilities it needs.

| Responsibility | Owner | Public boundary to offer |
| --- | --- | --- |
| Identity, dispatch, selection, progress, history, recovery, diagnostics | Windowless editor host | Immutable snapshots, scoped services, operation requests and results |
| Window, dock, focus, layout, popup, capture, input and accessible controls | Editor shell | View factories, host theme, widget and canvas operations, event routing |
| Asset type and semantics | Independently usable domain library with a thin host adapter | Versioned reader, validator, change preparation, dependency enumeration and encoder |
| Workspace, custom inspectors, tools, menus, visual graph or timeline | UI extension | Registrations and view state. It may depend on a public domain contract or use its commands |
| Preview clock, offscreen surface, picks, overlay submission | Optional viewport services | Capability queries, scoped targets, frame snapshots and queued callbacks |
| Compilation, import and cook | Domain library and optional host tool | Declared inputs, target and compiler identity, diagnostics, output manifest |
| Playback | Application and its chosen runtime libraries | Typed, validated runtime data. No editor host, SDK UI, MCP or graph layout |

An extension can supply several roles. A separate vendor can implement only
a view. First-party extensions use the same public contracts. Keep raw
`Controller`, window handles, private renderer structures and writable scene
pointers behind the host. Keep build and deployment in the existing
[project system](delivery.md). The diagram implies no new product kind.

## How one extension serves another

The host provides a small service directory. Each service has a stable
namespaced ID, major version, minimum table size and an owner. Request
services through a registration context limited to declared dependencies.
Keep the caller's identity and grants when forwarding a request. Vendors
can publish new service IDs without extending a central C++ enum.

| Proposed service | Typical operations | Lifetime and restrictions |
| --- | --- | --- |
| Commands | Describe, query availability, invoke, cancel | Per client and catalog generation. Handlers return structured results or a proposed change. |
| Documents | Read snapshot, prepare, preview, commit, undo, save | Per open document. Views observe changes through scoped subscriptions. Only the host publishes accepted edits. |
| Views | Mount, measure, paint, route input, invalidate, close | Per instance on the UI thread. Batch draw operations and borrow the canvas for one frame. |
| Jobs | Schedule, report progress, request cancellation, publish result | Per owner and input revision. A worker cannot access the live controller. |
| Viewports | Lease target, request pick, submit overlay, release | Per view and device generation. A missing service disables only rendering-dependent actions. |
| Vendor domain | Enumerate node types, describe pins, validate links, lower a graph | Per compatible domain version. Other extensions may contribute typed operators under a separate owner. |

For example, the effect domain can publish `studio.effect.operators`.
The timeline queries it for display names and pins. A third vendor adds
an operator through that service. The host tracks the registration owner
and dependency edges. It need not understand a particle, an emitter or
an operator. Service calls that change authored data must enter the same
dispatcher as a user edit. Queue change notifications after the transaction
completes. Observers can invalidate views or schedule later work.

## Registration and lifetime

Propose a small editor SDK with optional service tables. A static composer
owned by the embedding application and a separately staged native library
call the same registration code. The latter must work without recompiling
the editor. Avoid an edited list of feature names in the stock executable.

1. **Select and preflight.** Follow the [trusted launch policy](delivery.md#trust-and-failure-cases).
   Resolve the explicit set of staged products. Check unique owner IDs,
   build fingerprints and required services. Report missing dependencies
   and cycles with the chain. Resolve ties by stable ID. A required failure
   blocks the affected composition. An optional failure disables its
   dependents and leaves unrelated tools usable.
2. **Query.** One proposed C entry point, `NGIN_QueryEditorExtension`,
   exchanges a major version, byte size and function tables. Verify exact
   SDK build compatibility initially. Use fixed-width fields, opaque
   generation-checked handles, UTF-8 views with lengths, status codes and
   host-provided output writers. Copy returned descriptors on registration.
   Borrow inputs for the call only. Release retained resources through
   the allocating side. Keep exceptions, STL containers, RTTI, virtual
   objects and allocator ownership inside each binary. Offer C++23 wrappers.
3. **Register privately.** Associate every entry, callback, job and view
   with an unforgeable owner handle. Validate IDs, dependencies, schemas,
   service versions and references before publishing the owner's set.
   Require a single provider per exclusive service and type version.
   Resolve additive entries after all owners register. Roll back failed
   owners in reverse order. A failure leaves no partial menus or handlers.
4. **Activate.** Publish an immutable catalog generation, then construct
   views lazily on the editor thread. Run heavy work against immutable
   snapshots. Post completion back to that thread with owner generation,
   document token, revision, input fingerprint and target identity. Discard
   stale results and release their resources. Never mutate the catalog
   inside a callback or run nested writes.
5. **Close and retire.** Resolve dirty files while providers still work.
   Cancelled close restores the session. Otherwise block new calls, release
   capture, cancel previews, stop jobs, drain callbacks, wait for GPU
   completion, destroy views and histories, then revoke registrations and
   services in reverse dependency order. A timeout blocks teardown while
   code is in use. Keep binaries resident until process exit.
   Enable, disable or upgrade on restart. No live DLL replacement in v1.

Extension version, SDK build, command contract, document schema and cooked
format have distinct identities. Updating a toolbar does not migrate files
or invalidate a cook. A provider changing semantics must version its
contract and include the change in affected cache keys.

## What an extension author writes

Illustrative C++ wrapper, with errors collected by the registration batch.
The data provider owns the edit. The UI can be installed independently.

```cpp
Status RegisterEffectDomain(Registration& batch)
{
    batch.Document("studio.effect", 1, EffectCodec);
    batch.Command("studio.effect.rate.preview", RatePreview, PrepareRate);
    batch.Command("studio.effect.inspect", InspectEffect, ReadEffect);
    return batch.Finish();
}

Status RegisterTimeline(Registration& batch)
{
    batch.Requires("studio.effect", 1);
    batch.View("orbit.timeline", MakeTimeline);
    batch.EditorFor("studio.effect", "orbit.timeline");
    batch.Command("orbit.timeline.open", OpenView, ShowTimeline);
    batch.Place("asset.context", "open", "orbit.timeline.open");
    batch.Inspector("studio.emitter", MakeEmitterFields);
    batch.Tool("orbit.spawn", MakeSpawnHandle);
    return batch.Finish();
}
```

`RatePreview` denotes a typed contract with an edit grant, target constraints,
argument and result schemas and a preview lifecycle. `PrepareRate` reads a
snapshot and returns a proposed change. `MakeTimeline` receives view
services, a document token and command access. A headless host can load
only the first adapter. An alternative view can query `studio.effect.inspect`
and invoke the same rate command without linking the first UI.

## Commands, placement and automation

- Give every semantic action a stable namespaced ID, contract version,
  label, description, typed arguments and result, access class, required
  services, availability reason and handler. Reserve host namespaces and
  wire context fields. Keep existing public command IDs and the
  [current write protocol](../../guides/ngin-editor-automation.md#guard-a-change)
  working. Reject conflicting IDs or incompatible command versions.
- Menus, nested submenus, toolbars, context menus, shortcuts, double-click,
  palette entries and inspector controls reference an ID plus an argument
  binding. Place by surface, group, order and stable ID. Let a provider
  declare its own groups. Missing optional anchors generate diagnostics.
  Keep a visible shortcut conflict list. Prefer explicit user bindings,
  then the narrowest active scope. Leave unresolved ties unbound.
- Recompute context from the focused window, document, view, selection,
  target and active tool. Visibility controls clutter. Availability supplies
  a reason and tooltip. Every invocation resolves the ID and rechecks the
  generation, permissions, target and current state. Closing a menu or
  changing selection cannot retarget an outstanding edit silently.
- Route actions through one dispatcher. Keep hover and raw pointer samples
  local. Offer semantic equivalents for drags, graph wiring, scrubbing,
  picking, camera and view management. Report missing window or GPU
  capabilities in headless mode. Host trust dialogs stay local.
- Generate automation from the same contracts. Default external commands
  to local access until explicitly exposed and granted, including reads.
  Filter native discovery **and** execution by owner, granted access,
  session and capabilities. Page the native catalog by generation with
  bounded payloads before projecting tools and resources. Invalidate stale
  cursors and require rediscovery. Keep [MCP optional](research.md#where-automation-changes-the-design).
  Move cancellation and preview cleanup to generic operation handles so
  neither adapter switches on command names. Audit outcomes with redaction.
  Never expose native loading, function pointers or unrestricted file I/O.

## Documents and transactions

**Dispatch by type.** A stable asset ID and versioned type belong to the
content. A provider resolves format and schema, validates data and lists
dependencies. A compatible user choice selects the view, followed by a
project preference and then a sole eligible provider. With multiple choices
offer **Open With**. Double-click and command opening follow the same rules.
Never silently switch the codec, importer or cook target. Multiple views
share one document token and revision. View identity and selection remain
independent.

**Edit once.** Track a monotonically increasing concurrency revision
separately from history position and saved content identity. Use the same
sequence for a pointer drag, headless command or authorized agent.

| Step | Host behavior |
| --- | --- |
| Inspect | Return the target token, revision, stable element IDs and editable schema. Avoid row positions and transient pointers. |
| Prepare | Validate grant, request identity, expected revision, schema, dependencies and the entire change against a snapshot. Acquire a bounded preview lease for one writer on that document. |
| Preview | Show a draft and diff. Repeated samples replace that draft. Keep persisted bytes and undo unchanged. Reject a competing writer. |
| Commit or cancel | Revalidate inputs and owner. Atomically accept a validated change as one undo step, or discard the draft. A no-op creates no history. Support human acceptance or cancellation, expiry, disconnect and capture loss. |
| Undo and redo | Resolve the explicit document or focused view's document. Apply versioned data deltas or bounded snapshots through the provider. Advance the revision, update every view and compare to the savepoint. Never replay a file write or launch. |
| Save | Check the disk precondition and allowed root. Encode to a temporary file, validate and atomically replace. Preserve a recoverable draft on conflict or interruption. A save is a separate authorized operation. |

Keep existing scene and recipe histories independent during migration.
Start with single-document transactions. For a graph referenced by a scene,
edit the graph and assign its reference as separate explicit operations.
Reject unsupported multi-document atomic requests before mutation. Keep
retry deduplication scoped to a client and session. On ambiguous expiry
reinspect state. Journal only stable identifiers and bounded diagnostics.

A missing view can be replaced. A missing codec leaves the source untouched
and read-only. Retain recovery data, unknown optional metadata and layout
slots. Refuse destructive reserialization or a cook missing required data.
Migrate via a versioned provider in a scratch copy, show the diff and
require explicit save. Verify the original survives failure.

## Window, canvas and viewport services

**A panel is a factory.** Persist a stable view type, instance, document
identity, window placement and versioned view state separately from assets.
Map legacy numeric slots once, including floating windows. Restore unknown
tabs as dismissible placeholders. Bound layout size and depth. Handle
off-screen monitors, DPI changes, corrupt layouts and reset. Replace the
fixed seven-slot assumption in layout, paint, input and serialization
together. A closed view releases all input and subscriptions.

**Allow custom drawing.** Offer standard controls, property descriptors
with stable paths, units, ranges, mixed selection and reset, plus custom
editors keyed by type or property. Supply clipped drawing batches, text
measurement, theme tokens, images, hit regions, keyboard navigation,
accessible roles, text input, drag and drop and redraw requests. A timeline
or graph may draw and hit-test its own content. Keep a generic inspector
fallback. Follow [UI backend separation](../../architecture/decisions/0004-ui-backend-separation.md).
Evaluate [retained surfaces](../../guides/ngin-ui-surfaces.md) behind this
interface against the existing shell before requiring a UI migration.

**Lease a viewport.** The host owns the device, frame schedule and input
capture. Offer per-view camera and time, typed picking, overlays, gizmos,
offscreen previews and optional render services by capability. The editor
can host an asset turntable and a scene at once. A domain provides a
versioned preview packet to a compatible service. A custom renderer can
provide that service through a separate approved adapter. Keep raw device
sharing outside the portable UI contract. Unsupported rendering leaves
inspection, editing and headless validation available with a clear reason.

Route events to modal UI, existing capture, focused text controls, active
tool, then camera and shell defaults. Require explicit consumption. Cancel
capture on Escape, focus loss, view destruction, play transition or device
loss. Reject stale pick results by viewport, camera and document generation.
A device reset invalidates targets and schedules re-creation. A late frame
can never draw into a recycled view. Keep the existing project preview ABI
private while introducing these services.

# Proposed public interfaces for M10

These are review sketches. There is no registered command, codec, packet,
new SDK version or build dependency here. Today use the
[extension API](../../../Packages/NGIN.Editor/include/NGIN/Editor/Extension.hpp)
and [Embers sample](../../../Examples/Editor.Effects/README.md).

## One edit from three clients

A timeline drag, a replacement inspector and an agent use the same
descriptor for `fx.emitter.rate.preview`. The provider owns emitter
semantics. The host resolves the open document, validates permissions,
manages the draft and returns the diff. The adapter only translates the
discovered command schema. An agent needs no display to change a rate.

The [dispatcher](../../../Tools/NGIN.Editor/src/Commands.cpp#L528) checks a
session document and revision on writes and currently holds a single
preview owner. Preserve those preconditions. For several open documents
propose **additional** target arguments, initially scalar, resolved by
the host before invoking the provider. The target is an opaque string
bound to this session and open generation. Persistent emitter IDs use
decimal strings. Never trust a client-supplied path.

```json
{
  "command": "fx.emitter.rate.preview",
  "document": "session-document-token",
  "revision": "41",
  "requestId": "weld-rate-1",
  "arguments": {
    "target": "open-7-gen-3",
    "baseRevision": "12",
    "emitter": "27",
    "perSecond": 180
  }
}
```

1. Discover compatible targets and commands with the current grants.
   Inspect effect 7, revision 12, and emitter 27. The host checks both
   revisions before mutation. A matching session with a stale target still
   fails. A global revision change may require reinspection after an edit
   to another document. Accept this conservative conflict initially.
2. Validate the numeric range, stable ID, target type and ownership.
   Return the old rate 264 and draft rate 180, the new session revision,
   target revision and draft token. Validation failures change nothing.
   Repeating the identical request with the same client and request ID
   returns the original response within the host's deduplication window.
3. Preview again using the returned state or commit that draft using
   `document.commit` with fresh preconditions, explicit target and draft
   identity. Commit appends one history item. Cancel, disconnect or lease
   expiry restores 264. A late cook from the cancelled draft cannot win.
4. Save under a separate grant. Recheck the source baseline, validate
   and write through a temporary file. Undo after save restores content
   and dirtiness relative to the saved baseline. Keep recovery separate
   per canonical source path. Do not silently overwrite an external edit.

| Proposed operation | Authority | Expected reply or failure |
| --- | --- | --- |
| List emitters, module ports, current bindings and diagnostics | Read | Stable paginated IDs, type, unit, source and capability requirements. Suppress ungranted operations. |
| Add or reorder a module, connect ports, edit a key, change a rate or burst | Edit and draft ownership | A typed diff, source IDs, changed simulation range and dependent emitters. Reject cycles and stale IDs. |
| Seek, loop, solo, change camera or show overlap | View-local command or authorized isolated preview | View identity and tick. No document history. Without a display, expose CPU counts and explain unavailable visual operations. |
| Undo, redo, commit, cancel | Edit | Target revision and remaining history. A lease belongs to one client and target. |
| Save, discard, cook and export | Separate save, destructive or execute permissions as applicable | Disk conflict, recoverable job ID, cancellation or output fingerprint. No shell command from an effect. |

For a bounded scalar edit, adding a new effect command should need only
a public descriptor, parameter metadata and a provider callback. Begin
with stable IDs and scalar ports supported by the SDK. Review generic
structured arguments and atomic multi-edit validation before importing
large curves. Preserve a validation limit on both element count and bytes.
Never hide a new scripting language inside a string parameter.

## What gets authored

A system owns stable parameter IDs, an explicit timeline in ticks, ordered
emitters and event links. Each emitter owns stages in execution order.
A module declares typed ports, units, read and write sets, supported
backends, required inputs, revision and maximum work. A pure expression
can drive one port. Graph layout, selection, zoom, solo, isolation camera
and recent costs stay outside the program fingerprint.

Example of the design, using a single authored emitter and one reusable
curve. The names and units illustrate a possible codec. The current Embers reader requires its own
v1 format and will reject this example.

```json
{
  "version": 2,
  "tickHz": 60,
  "seed": "1701",
  "parameters": [
    {"id": "5", "name": "Wind", "type": "vec3", "unit": "m/s", "default": [0, 0, 0]}
  ],
  "curves": [
    {"id": "9", "domain": "normalizedAge", "interpolation": "smooth",
     "keys": [[0, 0], [0.12, 1], [1, 0]]}
  ],
  "emitters": [
    {
      "id": "27", "name": "Spatter", "capacity": 320, "space": "world",
      "spawn": [{"id": "31", "op": "rate@1", "perSecond": 264, "startTick": 0}],
      "initialize": [{"id": "32", "op": "launch@1", "speedMps": 7.9, "lifeTicks": 66}],
      "update": [{"id": "33", "op": "drag@1", "wind": {"parameter": "5"}}],
      "events": [],
      "outputs": [{"id": "34", "op": "streak@1", "opacity": {"curve": "9", "gain": 0.92}}]
    }
  ]
}
```

A project can supply a module built from approved operations without
adding runtime code. A new solver, data interface or output needs a
compatible compiler and runtime provider selected by the application.
A document cannot load a DLL or inject arbitrary shader text. Distinguish
an unsupported dependency from an invalid link. A reader that lacks a
required provider must preserve the source and refuse a lossy rewrite.

### Compilation steps

1. Parse with strict version, size and nesting limits. Resolve stable IDs,
   dependency revisions, units, coordinate spaces and required resources.
   Reject duplicate IDs, non-finite inputs, unordered keys, missing ports,
   failed type checks, invalid stage writes and overflow in size arithmetic.
2. Topologically order pure expressions with stable ID tie breaks. Keep
   explicit module order for state writes. Validate same-tick reads,
   reject cycles and compute worst-case births, child fan-out, reserved
   attributes, event storage, ribbon segments and transient memory.
   Report the chain of source IDs responsible for a failed budget.
3. Lower to a common typed instruction plan. Fold constants and remove
   unused attributes. Specialize simple analytic, CPU stateful and optional
   compute paths. Emit outputs separately so that changing an opacity curve
   leaves compatible simulation intact. Produce an explicit fallback table.
4. Key cooked artifacts by normalized semantic inputs, transitive content
   digests, compiler, module versions, target profile and backend layout.
   Preserve array order where it affects evaluation. Keep simulation and
   output subkeys and a development-only map back to source IDs. Repeated
   cooks must agree across process restarts and different checkout paths.
5. Validate a versioned immutable payload before allocation. Include
   bounded section sizes, counts, alignment, byte order, references,
   required capabilities and semantic fingerprints. Check truncation,
   overlaps, unsupported instructions and corrupt ranges. Stage a separate
   test artifact first. Any new NGAP entry or persistent scene reference
   requires its own format review, old-reader cases and migration plan.

Continue to load v1 using its own provider. An explicit import can offer
a new document after the user picks a world scale and sees the changed
spawn and random semantics. Preserve the old file and show both previews.

## C++23 boundary sketches

These signatures describe source-level responsibilities inside a matched
build. Concrete types, allocators and errors follow their eventual owners.
They are independent of the trusted DLL query ABI. Use the existing
versioned service lookup and size checks for the editor bridge. Never pass
standard library containers or exceptions across that ABI.

```cpp
// Tool-side descriptors and cook. Input spans last for one call.
struct ModuleDescriptor
{
    ModuleId id;
    std::uint32_t version;
    Stage stage;
    std::span<const Port> inputs;
    std::span<const Port> outputs;
    Requirements requirements;
    WorkLimit limit;
};

auto DescribeModules(CatalogView catalog, DescriptorWriter& out) -> Status;
auto Cook(SourceView source, DependencyView dependencies, TargetProfile profile,
          ArtifactWriter& out, DiagnosticWriter& diagnostics) -> Status;
```

A port carries its stable ID, value type, unit, space, frequency and
default or required binding. Frequencies distinguish per-instance inputs,
per-tick values, per-particle attributes and per-view samples. A per-view
port cannot drive shared simulation. Descriptors must remain queryable
without opening a device.

```cpp
// Runtime. Tick zero is the initialized state.
struct TickInputs
{
    std::uint64_t tick;
    std::span<const Event> events;
    std::span<const ParameterValue> parameters;
    FieldSnapshot fields;
};

auto LoadProgram(ByteView bytes, Limits limits) -> Result<Program>;
auto CreateInstance(const Program& program, InstanceDesc desc) -> Result<Instance>;
auto Advance(Instance& instance, const TickInputs& inputs) -> Result<TickCounts>;
auto Capture(const Instance& instance, CheckpointWriter& out) -> Status;
auto Restore(Instance& instance, CheckpointView saved) -> Status;
auto Publish(const Instance& instance) -> Result<FrameLease>;

// Optional output adapter. Call once per view.
auto AddPasses(RenderGraph& graph, const FrameLease& frame,
               const ViewInputs& view, OutputTargets targets) -> Result<DrawPlan>;
```

The instance retains the validated program. CPU advance consumes copied
tick inputs. A compute provider may queue immutable work and return
submission counts, with completed counters tagged later by tick. Caller
spans never outlive the call. A frame lease pins the published data and
program until all readers and fences retire. CPU readers see immutable
attributes. GPU consumers receive validated buffer ranges and a completion
dependency. The owning renderer imports them into its frame graph.

Reject a missing or repeated tick before mutation. Report capacity pressure
as counters. Return an explicit unsupported result for providers without
checkpoint support. Restore validates program, inputs and limits before
replacing live state. Preview seeking and game save policies belong to the
caller. The renderer cannot advance an instance through `AddPasses`.

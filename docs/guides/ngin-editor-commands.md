# Edit a scene

[NGIN.Editor](../../Packages/NGIN.Editor/NGIN.Editor.nginpkg) provides a
[Session](../../Packages/NGIN.Editor/include/NGIN/Editor/Session.hpp) for
editing one [scene document](ngin-scene.md). The package uses Scene and
Base IO. It works without a window, renderer or simulation. Select
`NGIN.Editor` version `0.1` in the project or link `NGIN::Editor` in CMake.

## Open and select

`Open(path, pack)` reads a regular file, parses the document, resolves its
mesh IDs against the [cooked pack](ngin-assets.md) and computes world
transforms before switching documents. The pack is borrowed only during
the call. On success the session records the absolute path and starts with
no selection and empty history. A failure leaves the current session intact.

`Select(id)` accepts any existing object, including a transform-only parent.
Use `Select(0)` to clear the selection. `Find(id)` returns a borrowed object
pointer or null. Reacquire it after each structural command or open. Display
`Name()` for people and retain the full 64-bit object ID for commands.
`WorldTransform(id)` returns an owned double-precision world matrix.

This example moves the selected object one metre along its parent's X axis.
Every fallible command returns an expected result with a UTF-8 diagnostic.

```cpp
#include <NGIN/Editor/Session.hpp>

auto MoveRight(NGIN::Editor::Session& session, NGIN::UInt64 id)
    -> NGIN::Editor::Session::Result
{
    if (auto result = session.Select(id); !result) return result;
    if (auto result = session.BeginEdit(); !result) return result;
    auto local = session.Find(id)->local;
    local(0, 3) += 1.0;
    if (auto preview = session.Preview(local); !preview)
    {
        (void)session.Cancel();
        return preview;
    }
    return session.Commit();
}
```

## Group a drag into one undo step

1. On pointer down, keep the initial local matrix and call `BeginEdit()`.
2. Derive each candidate matrix from that initial pose. Call `Preview(local)`
   to update the document and its affected subtree. The session keeps the
   last valid preview if a non-finite local or descendant pose would result.
3. On release, `Commit()` records a single change. On Escape, `Cancel()`
   restores the original pose. A cancelled or unchanged drag keeps redo
   history intact.

Use `PreviewTint(color)` in a single-object transaction to preview RGBA
multipliers. Cancel, undo and redo restore both the transform and the tint.
Use `SetLocal(local)` for a single change. All twelve affine entries survive
edits, including shear and reflection. A tool converting a world-space drag
to parent space must check whether the parent transform is invertible.

For a multi-object drag call `PreviewGroup(ids, worldDelta)` between
`BeginEdit()` and `Commit()`. Keep the same set of unique IDs and supply
an absolute world-space delta from pointer down on every preview. An object
under another selected root inherits the movement once. The command maps
each root back into its parent's local space. If an inverse fails or any
result overflows, the last successful preview remains intact. `Cancel()`
restores every initial pose. One undo reverses the entire committed drag.

For an explicit set of final local transforms and tints, call
`PreviewPoses(targets)` on an idle session. Each `Session::TargetPose`
contains a unique object ID, local matrix and tint. The session validates
the combined world transforms even when both parent and child change.
Invalid targets leave selection, history and the document intact. Finish
the staged preview with `Commit()` or `Cancel()`. Selection stays unchanged.

`Revision()` advances on a successful open, each recorded change, undo and
redo. Selection, preview, cancellation and save leave it unchanged. Scope
this number to the session instance. A replacement session can reuse
an earlier number.

While `Editing()` is true, finish the drag before changing the selection,
editing the hierarchy, opening, saving or navigating history. Transform
undo and redo target the original objects by ID and leave the current
selection unchanged. Committing a different change after undo discards
the old redo branch.

## Change the hierarchy

Each successful change below creates one undo step. Structural undo and
redo restore the corresponding selection. Watch `StructureRevision()` to
refresh hierarchy and asset rows after a change, undo, redo or open.
Transform previews leave that revision unchanged.

| Command | Effect |
| --- | --- |
| `Create(name, parent)` | Add and select a transform-only node. Zero means the scene root. |
| `SetLandscape(landscape)` | Validate a full [landscape](ngin-scene.md#optional-landscape-edits-and-camera) edit and record one undo step. A drag can include several disks. |
| `CreateMesh(pack, mesh, name, parent, local)` | Place and select an instance with an initial local pose and a validated mesh ID. |
| `PaintTiles(pack, mesh, cells, erase)` | Paint or erase up to 4096 unit-grid cells in the XY plane as one undoable edit. |
| `Duplicate()` | Copy the selected subtree with fresh IDs, remap parent links and select the copied root. |
| `Delete()` | Remove the selected subtree and select its former parent. Undo restores every object in document order. |
| `Reparent(parent)` | Preserve the selected world pose. Zero detaches. Cycles, unknown parents and singular destination transforms fail. |
| `Rename(name)` | Replace the selected object's UTF-8 name and retain its other authoring data. |
| `SetMesh(mesh, pack)` | Validate a mesh against the active cooked pack and assign it to the selection. Zero removes the binding. |

Pass the same active pack used for the scene when assigning assets.
Before swapping a recooked pack, call `ValidateAssets(proposed)`. This
checks the current document and mesh references in both directions of
the undo history. Keep the existing pack if validation fails.
The session reserves issued IDs across deletes and discarded redo branches.
Opening a document starts a new ID history. Discard delayed picks from
the previous document.

Painted tiles are ordinary mesh objects anchored at integer (x, y, 0) positions
with the optional `ngin.editor.tile` annotation. A stroke skips repeated cells
and occupied grid points with a hand-placed root sprite. Painting an existing
tile changes its mesh in place. Erasing leaves hand-placed sprites, parents
and linked prefabs intact. Each stroke preserves the selection unless it
erases the selected tile.

## Linked scene prefabs

`InstantiatePrefab()` creates a linked copy of the selected subtree at its
current placement. The original, in the same scene, is its source.
`PrefabRoot(id)` identifies the root of a linked copy from any of its
members. `PrefabSource(id)` reads its baseline and returns the original root
ID or zero if the source is missing. Cache that lookup until the structure
revision changes.

Use `RefreshPrefab()` on the instance to inherit name, mesh, tint and
descendant local transforms. Each property is compared independently to the
previous source value. Changed properties on the copy survive. Root placement
always belongs to the instance. Use `RefreshPrefab(true)` to revert those
overrides, or `UnlinkPrefab()` to keep current values and end inheritance.
Each operation is one undo step. A plain duplicate is an independent copy.

Use `InstantiateExternal(source, id, project, pack)` to copy a saved
subtree from a second open session. The root keeps its world transform
and becomes a root in the destination. `PrefabProject(id)` returns the
source project key for external links and an empty string for local ones.
External IDs are local to the source document. The editor resolves the
project name against the current workspace and supplies a saved session
to `RefreshExternal(source, project, pack, revert)`. Link metadata cannot
supply a file path. The destination pack must provide each referenced mesh.

The instance root carries an optional `ngin.editor.prefab` authoring
annotation. The runtime sees ordinary scene objects. A template can include
linked children. Each linked copy remaps their instance IDs and keeps the
inner links. Select the nearest instance to refresh it independently.
An outer refresh reads the saved or current state of its immediate source
and does not recursively open projects.
Refreshing requires the original source hierarchy and the original parent
relationships for all linked members. Missing or reparented members, source
structure changes and malformed links leave the scene untouched. Restore
the original hierarchy or unlink the copy to continue editing independently.
Deleting a source does not delete its copies.

## Build a reflected inspector

Select the optional `Inspector` library to use
[reflected property metadata](../../Packages/NGIN.Editor/include/NGIN/Editor/Inspector.hpp).
This adds NGIN.Reflection to the inspector application. The default commands
library and the scene player remain independent of it.

```xml
<Package Name="NGIN.Editor" Version="0.1">
  <Library Name="Inspector" />
</Package>
```

In direct CMake builds add the Reflection package before Editor and link
`NGIN::Editor::Inspector`. Call `ObjectProperties()` or
`TransformProperties(matrixMode)` during startup to register the built-in
inspector types and cache their layouts. Do this before retaining other
registry handles, since registration publishes a new generation.

`DescribeProperties(type)` visits reflected fields followed by properties
in declaration order. The returned array owns the name, label, type, group
and unit strings. Rebuild a layout after replacing its module. A missing
or stale type returns a diagnostic. Use the member key and the `property`
flag to look up a fresh field or property before accessing an instance.

| Member attribute | Value | Default |
| --- | --- | --- |
| `label` | Display text | Reflected name |
| `group` | Section heading | Empty |
| `unit` | Display unit | Empty |
| `step` | Positive finite double per scrub increment | Zero, host decides |
| `readOnly` | Boolean | False for writable members, always true for getter-only properties |

Object fields represent the ID, name, parent and mesh. Transform values
start with XYZ position in metres, followed by either rotation in degrees
and scale or the three rows of the local basis. These are inspector values.
Send changes through the session commands to enforce validation and undo.

## Save and recover

`Dirty()` compares the current history position with the last open or save
and includes a changed preview. Undoing back to the saved revision clears
the flag. If a new branch discards the saved revision, the session stays
dirty until saved or reopened.

`Save()` serializes and flushes a sibling temporary file. Immediately before
atomic replacement, the session compares the current file contents with
the exact bytes it last opened or saved. It reports an error for a changed,
missing or read-only file. This check detects external edits without relying
on timestamps. It does not lock out another writer between the comparison
and the final rename.

`SaveAs(path)` can recover the session to a fresh path in an existing folder.
It uses a rename that refuses to replace an existing destination. Passing
the current path runs the same checks as `Save()`. A failed save keeps the
previous file, active path, history and unsaved changes. To intentionally
discard edits, pass `true` for `discardChanges` to `Open` after the user
has confirmed the action.

### Recover committed edits

The host can opt into checkpoints without changing the saved scene. After
`Open`, call `ProbeRecovery(pack)` before enabling writes. It reports
`None`, `Available`, or `Conflict` if the original changed since the draft
was created. Invalid data fails validation and stays on disk. A draft
identical to the saved scene needs no intervention.

Call `Checkpoint()` after successful commits, undo, redo and save. It
skips unchanged revisions and rejects in-progress previews. The hidden
sibling `.<scene filename>.ngin-recovery` contains the original filename,
exact saved bytes and the serialized edit. Treat it as sensitive project
data. The session publishes through a sibling temporary file and checks
the previous bytes before updating or removing its own checkpoint.
Returning to a clean revision retires it. As with ordinary saves, the
comparison and rename are separate filesystem operations.

Never automatically accept a pending draft. After consent, call
`RecoverAs(newPath, pack)` to validate it again and publish a new file.
It refuses to overwrite any existing destination. Open the copy before
calling `DiscardRecovery()` on the previous session. Hosts can also offer
explicit discard. Declining leaves the old file untouched and blocks new
checkpoints for that document until the host resolves the offer.

## Run the focused tests

```sh
cmake -S Packages/NGIN.Editor -B build/editor-commands -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/editor-commands
ctest --test-dir build/editor-commands --output-on-failure --no-tests=error
```

On Windows, run from an x64 Visual Studio developer shell and configure with
`-DCMAKE_CXX_COMPILER=clang-cl`.

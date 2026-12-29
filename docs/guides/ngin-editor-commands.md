# Edit a scene

[NGIN.Editor](../../Packages/NGIN.Editor/NGIN.Editor.nginpkg) provides a
[Session](../../Packages/NGIN.Editor/include/NGIN/Editor/Session.hpp) for
editing one [scene document](ngin-scene.md). The package uses Scene and
Base IO. It works without a window, renderer or simulation. Select
`NGIN.Editor` version `0.1` in the project or link `NGIN::Editor` in CMake.

## Drive a scene through the editor

The [native command host](ngin-editor-automation.md) exposes the same session
to tools. Use `editor.commands` to check availability, grants and argument
schemas. Object and asset IDs cross the command boundary as decimal strings.
Use the host's document token and revision for writes. The host tracks
changes to editor state in addition to the session's scene revision.

On a disposable copy of [Grove](../../Examples/Engine.Scene/content/grove.scene.json),
query `scene.list` with `{"mesh":"102"}`, then `scene.inspect` with
`{"id":"3"}`. Inspect the parent transform before moving the west pine.
For example, replace the document and revision below with the values from
the latest reply. Send the JSON as one line to the native host.

```json
{"command":"scene.edit.preview","document":"from-editor-state","revision":"8","requestId":"pine-1","arguments":{"edits":[{"id":"3","translate":[1,0,0],"space":"local"},{"id":"3","tint":[1,0.5,0.25,1]}]}}
```

Check `result.changes` for the before and after values. The object moves
one metre in parent coordinates along its normalized local X axis. Use
`"space":"parent"` for the parent's axes, which are the default. A scaled
parent can change how far the object moves in world space. Finish with
`scene.edit.commit` or `scene.edit.cancel`, empty arguments, the new revision
and a fresh request ID. One Ctrl+Z reverses the committed move and tint.
`scene.edit.apply` validates and commits the same input in a single request.

Use up to 64 ordered entries. Later entries for an ID start from the earlier
ones. Set one transform per entry with `translate`, `local` (12 row-major
entries) or `field` and `value` (zero-based inspector index and replacement
value). Set `matrix` to true for matrix fields. A tint has four linear RGBA
channels in [0, 1]. An invalid entry rejects the whole batch. File writes,
hierarchy operations and other actions cannot be included in this batch.

| Task | Commands and arguments |
| --- | --- |
| Find objects | `scene.list` accepts `mesh` and `parent` filters. `scene.inspect` returns the local, world and parent matrices, inspector values, links and tint. |
| Inspect dependencies | `assets.list` shows the cooked pack. `assets.uses` finds objects by mesh or texture `id`, including normal and ORM texture references. |
| Select | `scene.select` takes `id`. Set `extend` to toggle a member, or use ID `"0"` to clear. |
| Change hierarchy | `scene.create` takes a name and optional parent and mesh IDs. For an unparented mesh supply both `x` and `z` to place it at ground level in the same undo step. An explicit `y` overrides the height. `scene.rename`, `scene.reparent`, `scene.mesh`, `scene.duplicate` and `scene.delete` take explicit target IDs. |
| Manage prefabs | `scene.prefab.instantiate` takes a source ID and optional workspace project name. Use an instance member ID with `scene.prefab.refresh`, `scene.prefab.revert` or `scene.prefab.unlink`. |
| Paint a 2D grid | `scene.tiles.paint` takes a mesh and integer `cells` like `[[1,2],[-1,0]]`. `scene.tiles.erase` takes just the cells. |
| Edit 3D terrain | `scene.landscape.list` returns wind, trees, strokes and `capabilities`. Check `paintAndTrees`, `streamHalfExtent` (XZ metres, zero for a local scene), `treeMin`, `treeMaxExclusive` and `treesPer16m`. `scene.landscape.paint` appends an array of XZ disks. Use `scene.landscape.wind`, `scene.tree.set` and `scene.tree.remove` for wind and planted trees. |
| Edit a track | `scene.camera.list`, `scene.camera.set` and `scene.camera.remove` use the 60 Hz track. Key positions are in metres and angles in radians. Use `timeline.seek` to view a tick. |
| Grade a 3D scene | `scene.postProcessing` reads the settings. `scene.setPostProcessing` updates one or more fields. `scene.resetPostProcessing` restores defaults. |
| Light a 3D scene | `scene.lights` lists point and spot lights. Use `scene.setLight`, `scene.setCircuit` and `scene.removeLight` to edit them. |

Page lists and asset uses with `offset` (starting at 0) and `limit`
(1 to 100, default 50). Landscape pages apply the same offset and limit
to both lists. Each tile or terrain stroke is a single undo step. Keep
requests within the host's size limit even when the scene format permits
more cells or disks.

## Lights and circuits

Choose **Window > Lights** or invoke `inspector.lights`. Use **Previous**
and **Next** to select a light, or send `inspector.selectLight` with
`{"id":5}`. **Add** places a point light at the camera focus. Drag a value
to preview it. Release for one undo step or press Escape to cancel.
**Spot** reveals the aim vector and cone half angles. **Shadow** requests a
shadow map from the renderer. The renderer may have fewer available maps
than requests. **Object** returns to the object inspector.

Light and circuit IDs are **integers** in commands. Queries page through
authored values with `scene.lights`, returning `total` and `lights`.
Use [the scene fields](ngin-scene.md#local-lights) in `scene.setLight`.
A new ID creates a light with defaults. An existing ID changes only the
specified fields. For example, `{"id":5,"color":[1,0.4,0.1],"intensity":3}`
changes the color and intensity together. `scene.removeLight` takes a light
ID and requires the destructive grant.

Use `scene.setCircuit` with `{"circuit":2,"enabled":false}` to turn off all
members in one undo step. Switching preserves intensity. A mixed circuit
turns all members off when clicked. Undo restores individual switch states.
The lift door control appears when one object has a positive numeric
`doorLift` annotation. `scene.toggleDoor` moves its local Y between zero
and that height in metres. With multiple doors pass an explicit object
ID as a string, such as `{"id":"9001"}`. Save scene edits with Ctrl+S or
`scene.save`.

In a compatible lit preview choose **Surface**, **Probes** or **Direct**.
The second row compares native AA with 150% and 200% rendering. These
[preview commands](ngin-editor-automation.md#inspect-local-lights) leave
the scene and undo history unchanged. Pass `--lights-panel` to a 3D window
or capture, or `-LightsPanel` to `Open-Editor.ps1`.

## Scene post processing

Open [Post FX](ngin-post-processing.md#author-a-scene) in a 3D viewport.
Read `scene.postProcessing` to get the complete authored values. Pass only
the fields to change in `scene.setPostProcessing`. For example, to try AgX
and bound automatic exposure to a four-stop range, use these arguments.

```json
{"tone":"agx","automatic":true,"minEV":-2,"maxEV":2}
```

The editor validates the combined settings before applying them. A change
creates one undo step. Saving writes the settings to the optional
`postProcessing` object in scene JSON. Omitted fields use the defaults
below. A scene using all defaults needs no `postProcessing` object.

| Field | Default | Values |
| --- | --- | --- |
| `tone` | `classic` | `classic`, `interior`, `agx`, `aces2` or `neutral` |
| `ev` | 0 | Exposure compensation from −4 to 4 stops |
| `automatic`, `centerWeighted` | false, true | Enable eye adaptation and favor the center when metering |
| `minEV`, `maxEV` | −3, 2 | From −12 to 12 stops, minimum at most maximum |
| `speedUp`, `speedDown` | 3, 1 | Adaptation to brighter and darker light respectively, 0.05 to 20 stops per second |
| `lowPercent`, `highPercent` | 10, 90 | Metering percentiles from 0 to 100, at least one point apart in ascending order |
| `deadband` | 0.1 | From 0 to 2 stops |
| `temperature`, `tint` | 6500, 0 | White balance from 2000 to 12000 K and tint from −1 to 1 |
| `contrast`, `saturation` | 1, 1 | From 0 to 2 |
| `bloom`, `vignette` | 0, 0 | From 0 to 1, with 0 disabling each effect |

These settings can be authored without a live renderer. Use
[exposure preview commands](ngin-editor-automation.md#inspect-exposure)
to check availability, freeze adaptation or inspect the histogram.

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

# Edit scene transforms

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
pointer or null. A successful open invalidates previous pointers. Display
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

Use `SetLocal(local)` for a single change. All twelve affine entries survive
edits, including shear and reflection. A tool converting a world-space drag
to parent space must check whether the parent transform is invertible.

While `Editing()` is true, finish the drag before changing the selection,
opening, saving or navigating history. `Undo()` and `Redo()` target the
original object by ID and leave the current selection unchanged. Committing
a different change after undo discards the old redo branch.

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

## Run the focused tests

```sh
cmake -S Packages/NGIN.Editor -B build/editor-commands -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/editor-commands
ctest --test-dir build/editor-commands --output-on-failure --no-tests=error
```

On Windows, run from an x64 Visual Studio developer shell and configure with
`-DCMAKE_CXX_COMPILER=clang-cl`.

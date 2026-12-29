# Open a scene from the CLI workspace

The [native editor](../../Tools/NGIN.Editor/) consumes the CLI's
[editor snapshots](../reference/editor-protocol.md). The workspace lists
candidate players. Each product snapshot identifies an authored scene and
its cooked pack. Reading the snapshots starts no processes and changes no
files.

## Prepare the sample

Use the repository root, a current `ngin` and the
[scene player toolchain](../../Examples/Engine.Scene/README.md).
On Windows, run PowerShell 7 in an x64 Visual Studio developer shell.
For a trusted checkout, the [launcher](../../Tools/NGIN.Editor/Open-Editor.ps1)
prepares both players and opens the editor. It prefers the CLI under
`build/dev/Tools/NGIN.CLI` and otherwise uses PATH.

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1
```

Use `-NoBuild` on subsequent launches to reuse the stages and snapshots.
See the [controls and verification steps](../../Tools/NGIN.Editor/README.md).

To run each step yourself, put the current CLI on PATH and capture its JSON
as UTF-8. These inspection commands only describe the projects.

```powershell
New-Item -ItemType Directory -Force build/editor | Out-Null
ngin editor workspace --workspace NGIN.ngin |
    Set-Content -Encoding utf8NoBOM build/editor/workspace.json
foreach ($name in 'Engine.2D', 'Engine.3D') {
    ngin editor snapshot --project "Examples/Engine.Scene/$name.nginproj" --configuration Release |
        Set-Content -Encoding utf8NoBOM "build/editor/$name.json"
}
```

Stage each player in its own output directory. This builds the executable
and runs its declared generators. Keep the output paths below because each
player's `Stage` references the pack inside that directory.

```powershell
foreach ($name in 'Engine.2D', 'Engine.3D') {
    ngin stage --project "Examples/Engine.Scene/$name.nginproj" --configuration Release --output "build/players/$name"
    if ($LASTEXITCODE) { throw "Stage failed for $name" }
}
$editor = @('--project', 'Tools/NGIN.Editor/NGIN.Editor.nginproj', '--configuration', 'Release', '--output', 'build/editor/app')
$inputs = (Resolve-Path build/editor).Path
ngin run @editor -- --workspace "$inputs/workspace.json" --product "$inputs/Engine.3D.json" --product "$inputs/Engine.2D.json"
```

Append `--2d` to start in the 2D project. Repeat `--product` for the
snapshots you want to open. Use absolute paths after `--` because the
application runs from its stage directory. Refresh the snapshots after
changing manifests, configurations or workspace membership. Restage a
player after changing the [asset sources](ngin-assets.md).

## Explore Alder Basin

Open the [Basin scene](../../Examples/Engine.Meadow/content/kit/basin.scene.json)
with the project's Meadow preview. Rebuild the editor and provider together
on the first run. Use `-Api vulkan` to try the other backend.

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Basin -Api d3d12
```

The preview starts at the first key on a 90-second camera track. Try this
comparison before changing the scene.

1. Press **F1** and run **Pin current view for streaming**.
2. Run **Jump to next saved camera** a few times. Open **Details**, switch
   between **LOD** and **Blend**, then return to **Lit**. The counters show
   the resident pages and the work still pending.
3. Run **Swap with pinned view**. Both eyes request tiles from one shared
   budget while the viewport draws the active camera. Run **Release pinned
   view** to let the other region fall back to coarser pages.

Edit the survey post or either tree in the hierarchy. Use **Add camera key**
to store the current view at the playhead, replacing a key at that tick.
**Ctrl+S** saves the authored objects and camera track. Pinning, swapping
and inspecting a layer leave the document untouched. **F8** shows the cooked
editing meshes alone.

Open the terrain layout with **Ctrl+8**. Choose **Raise**, press **B** and
drag across the hillside. Release to rebuild the affected tiles. Choose
**Plant**, change the tree to Maple and click the new hill. Undo twice to
recover the previous view, redo twice and save. Brush centers fit within
±1536 m on X and ±2560 m on Z. The near ground mesh samples at 1 m.
A tiny disk between vertices can miss the mesh. Use a radius of at least
1 m for a visible height change. Manual trees have narrower limits on both
axes, from −512 m inclusive to 512 m exclusive, eight per 16 m cell.
The picker tests resting tree geometry. Wind and holes in leaf cards can
make the displayed edge differ from a pick.

Keep the root annotation `"meadowBasin": true` in a working copy. Add it to
an older Basin copy before opening with this preview. The file and scene
names can change freely. Use `-Scene Meadow` for the separate Alder Reach
game and its play controls. Its fixed terrain disables brush and tree
writes while preserving existing data. For exact coordinates,
see the [live commands](ngin-editor-automation.md#inspect-a-streamed-world).

## Run project tools

From a developer shell use the launcher above. Open **Projects**
(**Ctrl+4**), select the desired product, then choose **Project tools**.
One task runs at a time. You can continue working, switch documents or
move the panel to another window. The task keeps its original target.
The CLI uses files on disk. Save the scene before launching or packaging.

| Action | CLI operation | Result |
| --- | --- | --- |
| Validate | `validate`, then `doctor build` | Check the manifest, dependency resolution and local tools. |
| Cook | `cook` | Run project generators. Use **Ctrl+R** to reload a scene player's pack. |
| Build | `build` | Compile the product using its resolved graph and configuration. |
| Launch | `run` | Build and stage the product, then supervise the external player until it exits. |
| Package | `publish` | Build, stage and apply the project's sole Publish plan. |

**Output** shows the last 300 lines. Use the wheel to review them and
**Latest** to return to the newest messages. Maximize the panel with
**Ctrl+Space** over it for long paths. Each invocation writes a fresh
log to `build/editor/logs`. The process runner stops a command after
32 MiB of combined output. **Stop** cancels the command tree. Closing the
editor also cancels active work. A failure shows a diagnostic and exit
status when available. Run **Validate** from a developer shell if CMake,
Ninja or the compiler cannot be found.

For manual startup, append `--project-tools <absolute-ngin-path> <absolute-workspace-root>`
to the editor arguments. Use this only for trusted projects and tools.
Snapshots never choose the CLI executable or supply a command line.
The editor uses the matched product manifest, configuration and the
output directory identified by the generated pack's file roles.
Standalone scene files and recovery copies have no project actions.

An independent 3D preview can supply `--extra-project <product-snapshot> <absolute-output>`
alongside `--extra-3d`. The executable must be present in the workspace
and stage the exact selected scene. An explicit preview can select one
of several staged scenes that share a single cooked pack. Normal workspace
discovery still requires an unambiguous scene. If a newly added scene
fails to match a Stage input, rerun the launcher without `-NoBuild` to
refresh the project snapshot. The launcher associates Briar with
`Engine.Forest`. Its CLI cook runs the game's generators. To rebuild the
separate lightweight editing pack, launch with `-Scene Briar` without
`-NoBuild`.

## Preview a material or lighting edit

Edit a mesh's [material](ngin-assets.md#author-a-material) in its asset
source. Press **Ctrl+Shift+R** in a workspace with the source inputs
available to recook in memory. Look under Details for the template and
map IDs. Thumbnails reflect base colour, alpha cutoff and emission.
**Ctrl+R** restores the staged pack. A successful reimport updates the
viewport without overwriting the pack or the scene.

To experiment with 3D lighting on a trusted checkout, launch with an
explicit [live fragment shader](ngin-live-shaders.md).

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -ShaderPath .\Packages\NGIN.Renderer.3D\shaders\Surface.ps.hlsl
```

The executable accepts `--shader-path` followed by an absolute
`.ps.hlsl` path. Edits to that stage and its known includes trigger a
background build. **Ctrl+Shift+F5** requests a fresh build. The last
working shader stays visible if compilation or resource validation
fails. Check the status message and console for diagnostics. Keep the
[3D vertex interface and texture slots](ngin-renderer.md#multiple-views-and-frame-inspection)
when editing a fragment. This affects the standard cooked 3D viewport.
The 2D project, meshlet inspection and external forest preview have their
own lighting paths.

## How selection works

The [workspace reader](../../Tools/NGIN.Editor/src/Workspace.cpp) requires
ready `NGIN.EditorWorkspaceSnapshot` v2 and `NGIN.EditorProductSnapshot`
v1 envelopes.

1. A candidate is a native executable with `Inspect` and `Stage`
   capabilities. Its workspace ID appears in the direct consumer list of
   exactly one of `NGIN.Renderer.2D` and `NGIN.Renderer.3D`. The package
   selects the pipeline. CMake entries, tools that consume both renderers
   and standalone projects without workspace package relationships are
   omitted.
2. Workspace and product snapshot IDs use different inputs. The canonical
   manifest path, product boundary and authored name identify the same
   project across both snapshots.
3. The selected product must supply one authored `.scene.json` and one
   `.ngap` through project `StageInput` roles. The scene must lie inside
   the product boundary. The pack path must match the generated
   `ActionOutput` relative to the build's `actions` directory. When the
   caller supplies a build output, the reader checks that directory too.
   Missing or ambiguous roles fail before a document opens.

For these products, the editor opens the document under
`Examples/Engine.Scene/content/`. Saving it changes the authored file.
The [players](../../Examples/Engine.Scene/) use their staged copies by
default. Restage to pick up saved edits or pass an explicit scene path.

## Compare a saved scene with a player

To experiment without changing a checked-in file, start with a fresh
copy. Run the following in the same shell after the manual steps above.
Edit a transform, save, then close the editor.

```powershell
$inputs = (Resolve-Path build/editor).Path
$copy = Join-Path $inputs "grove-$([guid]::NewGuid()).scene.json"
Copy-Item Examples/Engine.Scene/content/grove.scene.json $copy
$pack = (Resolve-Path build/players/Engine.3D/actions/generated/content.ngap).Path
Push-Location build/editor/app/stage
try { & ./bin/NGIN.Editor --scene $copy --pack $pack }
finally { Pop-Location }
```

Use `--inspect-scene` in both programs to compare the saved scene. The
player still maps its own staged pack, so a change in a referenced asset
revision is visible in the comparison. Run the staged programs directly so
CLI action diagnostics stay out of the CSV.

```powershell
Push-Location build/editor/app/stage
try {
    $authored = & ./bin/NGIN.Editor --scene $copy --pack $pack --inspect-scene
    if ($LASTEXITCODE) { throw 'Editor inspection failed' }
} finally { Pop-Location }
Push-Location build/players/Engine.3D/stage
try {
    $played = & ./bin/Engine.3D --scene $copy --inspect-scene
    if ($LASTEXITCODE) { throw 'Player inspection failed' }
} finally { Pop-Location }
Compare-Object $authored $played -SyncWindow 0
```

An empty comparison means the rows matched. Each CSV row contains a
mesh instance's stable scene ID, mesh ID and revision, texture ID and
revision, the twelve row-major components of its initial 3×4 world
transform, then the red, green, blue and opacity multipliers.
Rows follow scene ID order. Keep the IDs and revisions as
decimal integers or strings to preserve all 64 bits. Transform-only
parents contribute to their descendants' world matrices. For 2D, use
`quad.scene.json`, the `Engine.2D` pack and player, and add `--2d` to
the editor arguments.

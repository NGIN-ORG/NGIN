# M9.10.0 · Native editor dependency audit

Source snapshot `4e6187f` (M9.9). This is a static review. The extraction
sequence below is proposed work.

**Can an external team ship a complete tool today?** A team can drive the
editor over commands, contribute a compiled-in command or supply a trusted
scene renderer. A separately built material, particle or terrain editor
still needs changes to the host to own a dock, route gestures and join
document history. The largest constraint is the distribution of those
decisions across the executable.

## Where the boundaries are today

| Surface | Reusable today | Where the host knows the feature |
| --- | --- | --- |
| Composition | The [editor package][pkg] exports scene editing and optional reflection-based property inspection. [Property descriptors][props] own their display strings. | The target named [NGIN.Editor.Commands][package-build] contains session, structural and prefab code. The actual command registry, controller and tool implementations live in the [executable's EditorModel][tool-build]. A third party depending on the package alone cannot register a view. |
| Commands | [Command descriptors][commands] carry IDs, parameters, availability, execution and access. [Measure bounds][bounds] shows a contribution that needs no custom palette or wire adapter. The [palette][palette] copies display data and resolves stable IDs again. | [Startup][startup] registers known functions by name. Handlers receive a mutable internal controller. [Removal][remove] checks action and prefix, with no contributor ownership. [Binding and native dispatch][binding] special-case tools and can bypass the named handler. The all-actions test checks binding presence. UI and automation parity still need behavioral tests. |
| Docking and menus | The [desktop][dock] already handles tab movement, splitting, floating, maximizing and restoring windows. | Seven panel types determine fixed window and node capacities. [Layout persistence][save-layout] stores integer panel slots with v1/v2 rules. [View geometry][layout], [paint][paint], [Window menu][menu], [context menus][context] and [keyboard and pointer routing][input] choose tools independently. Adding an enum member alone cannot deliver a usable panel. |
| Scene documents | [Session][session] handles preview, history, savepoints and recovery. [Scene authoring metadata][scene] preserves opaque members and supports object annotations. | [History entries][history] have explicit slots for poses, structure, landscape, post processing and lights. An annotation alone provides no session command, undo or migration. The controller's [open scene][open] owns one active session alongside cooked bytes and a separate recipe book. |
| Materials and meshes | [Recipe history][book] already supports undo, redo, save and bake independently. [Material commands][assets] expose graph replacement and inspection. | [Sidecar I/O][sidecar] derives recipe and baked paths from the scene. The inspector branches on [four asset pages][pages], binds controls to [encoded row positions][rows], and [keyboard focus][shortcuts] selects scene or asset history. The [material evaluator][material] has scalar/RGB pins and named outputs. Habitat rules have their own bounded, ordered scalar evaluator. |
| Landscape | [Typed batches][world] and native tools share scene validation and sampling. The [proposal][proposal] can display conflicts and compare before/after. | Local drags use a controller-owned draft. Remote preview changes the session temporarily. [Apply][apply] calls the session directly. [Surface binding][binding] points at legacy paint even for a bend. [Input][gesture] switches on map versus perspective and [render submission][submit] explicitly requests a valid plan. |
| Viewport | [PreviewProvider v11][preview] has creation, drawing, destruction, picking, play and height hooks. [Loading][loader] restricts a trusted module to its chosen source. | One active provider receives borrowed C++ engine objects and a frame with built-in landscape, lighting and rendering fields. Its version check protects a matching build. It supplies neither an independent panel API nor a stack of overlays, gizmos and tool input handlers. |
| MCP | [Native dispatch][dispatch] owns grants, revision checks, retry identity and preview ownership. [Python discovery][mcp] projects granted commands and parameterless reads. | [Preview completion][finish] and [cancelled replies][cancel] explicitly name pose and landscape command families. A new preview family needs both paths updated. [Each tool or resource request][refresh] constructs a registry from the full command catalog. Tool paging therefore still depends on one bounded native response. |

## Extraction sequence to test

1. **Start with one external command.** Move the bounds example behind a
   published registration surface with owner-scoped teardown, a read-only
   snapshot and service lifetimes. Build it outside the editor source tree.
   Verify discovery, duplicate rejection and removal with the palette open.
2. **Make panels and input data-driven.** Key contributions by stable IDs,
   migrate existing numeric layouts and retain missing panes for later
   restoration. Let a font-aware panel supply layout, hit targets, context
   actions and focus together. Prove a detachable inspector can close during
   a gesture without leaving capture or command callbacks behind.
3. **Extract material editing first.** Preserve independent scene and recipe
   histories, save conflicts, dirty prompts, reimport and bake. Route native
   and remote operations through the same typed edit boundary. Generalize
   preview ownership and cancellation before adding another document type.
4. **Use terrain to test the viewport contract.** Add scoped picking, overlays,
   tool capture and validated draft submission. Rerun the protected bend,
   stale proposal, single undo, disconnected client and save/reopen cases.
   Keep the renderer selectable independently of terrain authoring.
5. **Use particles as the external acceptance test.** A separate package
   should contribute a document, graph, inspector, preview clock and cook
   action without adding a host enum value, switch arm, command-family
   exception or player dependency on the editor. Reuse graph interaction
   where useful. Each authoring domain owns its node semantics.

## Reproduce the scope check

From the repository root in PowerShell, the following returns 94 actions
excluding the two sentinels, then 17, 16 and 19 matching source files.
These are coupling indicators. They do not measure runtime cost.

```powershell
$src = 'Tools/NGIN.Editor/src'
$header = Get-Content -Raw "$src/Controller.hpp"
$body = [regex]::Match($header, '(?s)enum class Action\s*\{(.*?)\}').Groups[1].Value
($body.Split(',') | Where-Object { $_.Trim() -notin 'None','Count' }).Count
foreach ($pattern in 'Action::','Panel::','Controller.hpp') {
    (rg -l -F $pattern $src | Measure-Object).Count
}
```

Useful regression anchors include [command bindings][test-command],
[stale palette entries][test-palette], [layout round trips][test-docking],
[world replay][test-replay] and [MCP ownership][test-mcp].

[pkg]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Editor/NGIN.Editor.nginpkg#L8
[props]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Editor/include/NGIN/Editor/Inspector.hpp#L15
[package-build]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Editor/CMakeLists.txt#L10
[tool-build]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/CMakeLists.txt#L13
[commands]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Commands.hpp#L19
[bounds]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/BoundsExtension.cpp#L8
[palette]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Palette.hpp#L17
[startup]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Commands.cpp#L125
[remove]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Commands.cpp#L200
[binding]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Commands.cpp#L347
[dock]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Docking.hpp#L12
[save-layout]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Docking.cpp#L370
[layout]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Layout.cpp#L146
[paint]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Panels.cpp#L215
[menu]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Layout.cpp#L470
[context]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Pointer.cpp#L55
[input]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Interaction.cpp#L469
[session]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Editor/include/NGIN/Editor/Session.hpp#L18
[scene]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Scene/include/NGIN/Scene/Document.hpp#L13
[history]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Editor/include/NGIN/Editor/Session.hpp#L105
[open]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Controller.hpp#L40
[book]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/AssetRecipes.hpp#L103
[assets]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/AssetCommands.cpp#L249
[sidecar]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/AssetRecipes.cpp#L380
[pages]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/AssetRecipes.hpp#L67
[rows]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/AssetInspector.cpp#L420
[shortcuts]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Controller.cpp#L1038
[material]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/SurfaceGraph.cpp#L23
[world]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/WorldCommands.cpp#L115
[proposal]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/WorldTools.cpp#L323
[apply]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/WorldTools.cpp#L360
[gesture]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Interaction.cpp#L642
[submit]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/ScenePreview.cpp#L168
[preview]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Packages/NGIN.Editor/include/NGIN/Editor/Preview.hpp#L41
[loader]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/ScenePreview.cpp#L10
[dispatch]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Commands.cpp#L430
[mcp]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/mcp.py#L270
[finish]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/src/Commands.cpp#L245
[cancel]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/mcp.py#L425
[refresh]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/mcp.py#L400
[test-command]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/tests/CommandTests.cpp#L185
[test-palette]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/tests/PaletteTests.cpp#L190
[test-docking]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/tests/DockingTests.cpp#L17
[test-replay]: ../../../Tools/NGIN.Editor/tests/WorldReplay.py
[test-mcp]: https://github.com/NGIN-ORG/NGIN/blob/4e6187faef29599907c2bccda3d138ed435b8a51/Tools/NGIN.Editor/tests/McpTests.py#L273

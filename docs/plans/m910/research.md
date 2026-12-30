# Which editor extension patterns fit NGIN?

M9.10.0 · Design research · 30 December 2026

A material artist should be able to open the same asset in a node editor
or a compact parameter editor from a different vendor. A particle artist
should be able to install a timeline, simulation preview and custom tools
together. The decisive question is who owns the asset when a window closes
or the authoring package disappears.

This is a review of public documentation and [the M9.9 sources](current-editor.md).
The recommendations are design judgments. We did not benchmark competing
editors, test their binaries or adopt a dependency.

## Lessons from other editors

| Evidence | What we would take | Failure to design against |
| --- | --- | --- |
| Unreal Engine separates [editor and runtime loading](https://dev.epicgames.com/documentation/en-us/unreal-engine/plugins-in-unreal-engine). A tool can [extend a named menu](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Developer/ToolMenus/UToolMenus/ExtendMenu) before it exists. Epic's [asset action example](https://dev.epicgames.com/documentation/en-us/unreal-engine/API/Developer/AssetTools/ToolTip?application_version=5.3) removes contributions by owner. | Give each registration an owner. Target stable menu and section IDs. Resolve after registration. Keep the editor binary out of the player. | A misspelled or retired anchor silently hides a command. Report unresolved placements and keep eligible commands searchable. |
| Unity distinguishes [global and component tools](https://docs.unity3d.com/6000.0/Documentation/ScriptReference/EditorTools.EditorToolAttribute.html) and dispatches [scripted importers](https://docs.unity3d.com/6000.0/Documentation/Manual/ScriptedImporters.html) by file extension, with rules for built-in formats. | Separate eligibility for a selection, ownership of a source format and choice of editing UI. | Installing a nicer editor should never silently switch the cooker or change previously built bytes. |
| Godot's [EditorPlugin](https://docs.godotengine.org/en/stable/classes/class_editorplugin.html) can handle an object, edit it and receive viewport input. Plugins can own a [central view](https://docs.godotengine.org/en/stable/tutorials/plugins/editor/making_main_screen_plugins.html). Its [undo manager](https://docs.godotengine.org/en/stable/classes/class_editorundoredomanager.html) can infer a history from an object. | Support whole workspaces and small inspectors. Pass explicit document, selection and viewport identities into tools. | A shared material is reachable from several scenes. Guessing history from focus or the first selected object can undo an edit in the wrong file. |
| VS Code [contribution points](https://code.visualstudio.com/api/references/contribution-points) distinguish menu visibility from command enablement. [Custom editors](https://code.visualstudio.com/api/extension-guides/custom-editors) can have multiple views of a document. [Workspace Trust](https://code.visualstudio.com/api/extension-guides/workspace-trust) considers which features can execute workspace content. | One command with several placements, a shared model with independent views and explicit trust for executable code. | A hidden command can still be called remotely. Recheck grants and state in the dispatcher. Separate the decision to load code from permission to invoke its tools. |
| Qt Creator [orders initialization and coordinates asynchronous shutdown](https://doc.qt.io/qtcreator-extending/plugin-lifecycle.html). Qt documents [binary compatibility checks](https://doc.qt.io/qt-6/deployment-plugins.html) for plugin deployment. | Resolve dependencies before activation, publish whole registration sets together and drain work before shutdown. Initially support one matching SDK build. | A live job, history callback or GPU submission can outlive a closed panel. Keep native code resident through shutdown and require restart to change the set. |

## Why a graph canvas alone fails the test

Unity's [Shader Graph custom function](https://docs.unity3d.com/Packages/com.unity.shadergraph@17.0/manual/Custom-Function-Node.html)
can depend on HLSL in a separate file. A useful material tool must identify
the files and compiler target behind a node. A visually unchanged graph can
require a rebuild. A missing dependency should identify the offending node
and leave the last successful preview intact.

Unreal's [Niagara overview](https://dev.epicgames.com/documentation/en-us/unreal-engine/overview-of-niagara-effects-for-unreal-engine)
describes systems, emitters, modules and dynamic inputs. An effect stack
also has execution order, time and state. Dragging a node visually and
changing when it runs are different edits. We should share pin interaction,
curves, text editing, selection and diagnostics. The domain owns evaluation,
execution order, validation, target support and cooked output. A vendor
must be free to ship a stack or custom canvas without adopting our graph UI.

## Where automation changes the design

The [MCP tools specification for 2025-11-25](https://modelcontextprotocol.io/specification/2025-11-25/server/tools)
defines discovery and an optional tool-list change signal. NGIN's
[adapter](../../../Tools/NGIN.Editor/mcp.py#L18) currently advertises empty
tool and resource capability objects and handles [two protocol paths](../../../Tools/NGIN.Editor/mcp.py#L370).
A new editor should contribute a command once. The native dispatcher must
filter the catalog by grants, expose schemas and prevent an expired tool
from running. Use a catalog generation and fresh discovery on reconnect.
Only emit change notifications under a protocol and transport that support
them when advertised. Test both supported paths separately.

## Alternatives considered

| Approach | Benefit | Decision for this review |
| --- | --- | --- |
| Add one more compiled-in editor per domain | Quick path to a polished native tool | Retain static composition as a convenience. Require a second build that extends an unchanged host. Otherwise private dependencies remain invisible. |
| Publish the current controller and allow direct scene writes | Small initial API effort | Decline. The controller links specific tools and mutable state. Direct writes bypass preview conflicts, undo, replay and MCP. |
| Restrict plugins to an external command client | Easy process isolation and language choice | Keep for automation. A custom canvas also needs synchronous focus, text, drag capture and frame presentation. |
| Expose raw C++ UI and GPU internals in every DLL | Maximum freedom in a matching checkout | Prefer an opaque, versioned host boundary with optional C++ wrappers, custom drawing and leased preview targets. Budget for glue code and measure calls per frame. |
| Promise a stable binary SDK and live reload immediately | Easier distribution if successful | Defer both. First prove replacement, recovery and headless workflows. A trusted in-process crash can still terminate the editor. |

A recommendation should change if the independent example needs a host
patch, if a plugin cannot draw its own timeline at interactive rates, or if
removing a tool can change an asset on disk. Those are failures of the
contract even when the menus look correct.

# M9.0 · Editing a bend in Alder Basin

[Open the interactive study](landscape-study.html) · [Architecture](architecture.md) ·
[Fixture and budgets](../measurements/m90-review.md) · [Existing native controls](../../guides/ngin-editor-workspace.md#explore-alder-basin)

**Review model.** Open the HTML from a checkout in a browser. It works
offline and makes no requests to NGIN. This is a proposed Landscape
workspace with an illustrated 64 × 48 m plan and a small set of rules.
The map uses the fixture's coordinates. The terrain colours, contours,
trees and water are illustrative. No project files are opened or saved.
The standalone study resets on reload.

## A two-minute review

1. Drag the orange diamond toward the maple or set **Bend Z** to 0.
   The obstruction should be legible even with the tile lines hidden.
   Continue to +9 m or choose **Try south bend** from the starting view.
2. Select **Why here?** and **Fern · new bend**. Toggle **Before**.
   The fern qualifies for the habitat in both states. The road is decisive.
   Inspect **Grass · original bend** to see why the old tread can recover.
3. Return to the proposed edit, choose **Apply**, then **Undo**. The
   original route, placement decisions and forest return together.
4. With the north bend active, select **Birch · west stand**, then
   **Keep this birch** and **Apply**. Try the south bend again. A new
   constraint protects the birch. Cancel and undo to release it.
5. In **Habitat**, change the radius or reduce density to zero. Inspect
   the fern again. The same empty point now has a different explanation.

![Study showing the initial editable road](../../journal/m90/road.png)

The diamond is movable. The round points are fixed in the study.
The native design would allow selecting any unlocked anchor. The study's
one-click south bend is a reproducible example of moving an anchor.
It does not search for an optimal route.

## Proposed native workspace

Reuse **Ctrl+8**, the terrain layout. Keep perspective as the default
large view, with a relief map in the Landscape dock. Double-click the
map title or choose **Work in plan** to exchange them. The study shows
the enlarged plan. Keep both views on the same draft, selection and
undo stack. Frame a selection from either view. Preserve each camera's
orientation, zoom and layer visibility across switches.

| Artist's task | Primary surface | What appears only when relevant |
| --- | --- | --- |
| Shape the valley | Perspective or relief map, tool radius and strength | Raise, lower, smooth, flatten to sampled height, stamp, erosion extent, material mask and before/after profile |
| Lay out a track | Centreline, width handles, shoulder boundary | Grade plot, cut and fill, invalid intervals, junction, crossing choice and slope limits |
| Plant a stand | Paint or outline a zone, choose a preset | Edge profile, priority, age and species weights, exposed slope, moisture, gaps, negative space and per-layer contribution |
| Shape a stream | Source, outlet and direction markers | Bank profile, basin extent, affected outlets and crossing conflicts |
| Keep a landmark | Select one result and choose **Keep this tree** or **Protect ground** | Scope, appearance source, attachment to ground, parent and child relationships, clearance |
| Diagnose a result | **Why here?** on an object or empty point | First veto, inherited masks, rule values, address, current revision and **Open rule** |
| Finish a world | Review changed area, Apply, Save | Separate cook command, output status, stale dependencies, recovery and package size |

Use the [native workspace conventions](../../guides/ngin-editor-design.md).
One orange highlight identifies the active tool. Ordinary work shows the
selected object's properties and a short result. Keep tile edges off until
requested in the native design. The study starts with them visible for
the seam test. Keep IDs, timings, cache information and revision counters
in inspection and diagnostics. Do not duplicate the same fields in a
floating palette, a sidebar and the viewport.

### Input, windows and recovery

- **Pointer.** Click to place a point. Drag to move it. Double-click a
  segment to insert a point and double-click a hierarchy item to frame
  it. Enter completes a sketch. Escape cancels the current gesture,
  then the pending edit. Returning to the original values removes the
  draft without an undo entry. Show the unit beside every numeric input.
- **Navigation.** Preserve right-drag fly, WASD, Q/E, wheel speed and
  Shift plus right-drag orbit. A stationary right-click or Shift+F10
  opens the context menu. Keep the existing B brush gesture. No
  navigation action paints, moves a point or changes history.
- **Keyboard.** Tab through controls. Provide signed numeric positions,
  per-point selection and explicit insert, pin and remove actions through
  the palette. Hover and focus show the shortcut or a concrete disabled
  reason. Pair colour with text, a line style and a distinct handle shape.
  A colour-blind user should be able to locate the failed interval.
- **Docking.** Plan, perspective, rule graph and diagnostics can dock,
  float, maximize and return. A detached view shares selection and preview
  ownership. Test different scales and monitor removal. Hold pointer
  capture in the originating window. Capture loss cancels that gesture.
  Closing a panel preserves the document. Offer to resolve a pending
  edit before closing its last editing surface.
- **Narrow layouts.** Reuse one inspector and stack it below a small
  plan. Keep the first blocker, Apply and Cancel together. Show deep
  diagnostics on request. The study uses one stacked view below 761 px.
  The native implementation should use measured minimum dock sizes.

### Preview states

| State | Visible result | Allowed action |
| --- | --- | --- |
| Dragging | Handle and influence outline immediately. Old route dashed. Mark terrain as updating while it lags. | Move, release, or cancel the gesture. |
| Blocked | Mark the exact overlap and name the obstacle. Keep the last valid world visible underneath. | Continue dragging, change width, explicitly move the landmark, or cancel. |
| Local result ready | Changed terrain and planting together. **Before** temporarily displays the committed result. | Apply as one undoable edit or cancel. |
| Large dependency | Show the connected region and why a local brush affects it. | Accept the expanded scope or refine the change. A draft cannot masquerade as final terrain. |
| Stale or failed | Identify the input that changed or the task that failed. | Refresh from current state and review again. Never silently commit a stale preview. |
| Applied | Undo available. Dirty status follows the document. | Save the recipe separately. A cook can still be stale. |

## From a preset to its rules

Start with **Fern hollow**. Limit the first controls to radius, density
and falloff. In the native design, **Why here?** selects one site or
snaps an empty point to its nearest candidate *for inspection only*.
Show the sampled coordinates. If no site exists, explain the missing
layer or cell. A rejected site stays inspectable even though it has no
mesh. Never silently edit the nearest surviving plant.

![Study showing the reason for an empty patch](../../journal/m90/fern.png)

At (2, 8), zone weight 1 × density 0.75 × moisture 0.80 gives 0.60.
That exceeds the sample's threshold 0.32. The new route comes within
0.09 m, inside the 3 m exclusion. Increasing density cannot restore
this fern. The simplest way to see the cause is to choose **Before**.

**Open rule** would reveal this same operation in a dockable graph.
The graph, preset and inspector must refer to the same parameters.

```mermaid
flowchart LR
    Z[Zone falloff] --> S[Suitability]
    D[Density] --> S
    W[Moisture] --> S
    S --> T[Compare with site threshold]
    C[Route distance] --> V[Outside tread and shoulder]
    V --> F[Accepted ferns]
    T --> F
    F --> O[Instance output]
```

In the graph, focus the rejection node and isolate its mask in the map.
Show input units on connections. Dragging a node changes layout only.
Changing an exposed value edits this instance. Modifying the shared
preset requires a separate action listing dependent worlds. A new
connection with a cycle or mismatched units previews a reason and
leaves the graph intact. Offer **Return to landscape** without losing
the selected point. A large node canvas on first launch would impose
these choices on artists who only need to adjust a bend.

## Commands, automation and extension points

This is a **proposed** interaction contract. Today's
[registry](../../../Tools/NGIN.Editor/src/SceneCommands.cpp) supports
landscape painting and tree edits. The existing `scene.edit.preview`
handles transforms and tint. The following candidate names are design
examples. They cannot be invoked in the current player or editor.

| Proposed operation | Inputs and result | Authority |
| --- | --- | --- |
| `scene.landscape.inspect` | World bounds, layers, locked controls, units, preset versions and supported operations. Page long results. | Read |
| `scene.landscape.explain` | Explicit world XZ or site address, layer, committed or draft revision. Return typed values, decisive rule and upstream causes. | Read |
| `scene.landscape.preview` | Ordered typed edits against explicit IDs. Return ownership, revision, affected bounds, stale or pending products, conflicts and readiness. | Edit |
| `scene.landscape.diff` | Page the proposed change set, including overrides and dependencies. Read without owning the gesture. | Read |
| `scene.landscape.commit` / `cancel` | Resolve a specific draft with a fresh request ID. Commit validates the same inputs again and creates at most one undo entry. | Owning editor or authorized local user |
| `scene.save` | Retain the current separate save operation and on-disk conflict checks. | Save |
| World cook action | Only a registered, configured project job with a reviewed output destination. Return job status, results and cancellation state. | Jobs and required output grants |

An illustrative request in the native host's envelope follows. In an MCP
client, discover the actual tools and argument descriptions from the
[adapter](../../../Tools/NGIN.Editor/docs/mcp.md#discover-preview-and-commit).

```json
{
  "command": "scene.landscape.preview",
  "document": "example-document",
  "revision": "41",
  "requestId": "route-south-1",
  "arguments": {
    "edits": [
      {"operation": "moveAnchor", "route": "120", "anchor": "3", "x": 0, "z": 9}
    ]
  }
}
```

Resolve the address at selection time. In the example the artist would
see the signed change from −9 to +9 m, width unchanged, two protected
landmarks, the rejected fern and the recovering verge. If another client
has since removed anchor 3, return a conflict and fresh context. Replacing
41 with a newer revision automatically could overwrite someone else's edit.

Follow the [host's existing write safeguards](../../guides/ngin-editor-automation.md#guard-a-change).
Use decimal strings for 64-bit IDs, the response revision and a fresh
request ID for the next operation. Preserve byte-identical retry handling
within the current 64-success window, 60-second preview expiry, writer
ownership, permission checks, save separation and disconnect cancellation.
An edit batch containing a file write or job launch fails atomically.
Keep destructive removal under its own grant. Large bakes run separately
from interactive previews. Keep input below 64 KiB and page responses
below 1 MiB. Cap total edits and draft memory independently of page size.

Native actions, palette, context menu and MCP share typed operations.
The host registers commands with units, availability and undo semantics.
The adapter exposes the permitted subset. A headless evaluator can report
the same rules without a viewport. A capture request must report that a
window is unavailable. Reuse [command coverage tests](../../../Tools/NGIN.Editor/tests/CommandTests.cpp)
for every new gesture and verify native undo of an agent's accepted edit.
Use compile-time registration for the first custom rule. A binary plugin
interface and arbitrary code supplied by a client are outside this design.

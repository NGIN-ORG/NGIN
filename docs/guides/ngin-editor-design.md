# Native editor design notes

The main task is to place something in a scene, adjust a property and
test the result. A secondary task is to move a tool to a second monitor
and get the original layout back. These tasks set the order of controls.

## Research and tradeoffs

Nielsen Norman Group found that broad AI prompts often produced crowded
prototypes with mismatched controls and no clear priority. A study of
generated prototypes also found weaker results for originality than for
practical usability. [Observations from NN/g](https://www.nngroup.com/articles/vague-prototyping/)
and [prototype study](https://arxiv.org/abs/2605.15124).

A second risk is an interface that seems functional in a screenshot.
[Design Theater](https://arxiv.org/abs/2607.22928) found discrepancies
between generated designs and the interactions they promised. Check
actual pointer input, frame output and saved state. A screenshot is
useful for evaluating contrast, spacing and visual identity.

The tradeoffs below are design judgments based on documented workflows.

| Editor | Useful behavior | Risk for NGIN and response |
| --- | --- | --- |
| [Unity](https://docs.unity3d.com/6000.0/Documentation/Manual/CustomizingYourWorkspace.html) | Dragging a tab can group tools or make a separate window. | A tightly packed tab strip hides destinations. Show the area a drop will occupy before release and keep a separate window command. |
| [Blender](https://docs.blender.org/manual/en/latest/interface/window_system/areas.html) | A split can dedicate most of the display to the current task. An area can temporarily fill the window. | Corner gestures are easy to miss. Give each group visible controls, and keep the original split tree while maximizing. |
| [Godot](https://docs.godotengine.org/en/stable/tutorials/editor/customizing_editor.html) | Docks can float and users can restore layouts. | A restored position may belong to a disconnected display. Constrain positions on load and keep Reset Layout on the main window. |
| [Unreal](https://dev.epicgames.com/documentation/en-us/unreal-engine/content-browser-in-unreal-engine) | Content can stay out of sight until needed, then be docked for longer tasks. | Automatic dismissal can interrupt repeated placement. Give the asset browser a single persistent identity and an explicit close action. |

## Visual and interaction rules

- Give the work surface the most space. Keep one highlight for the active
  tool or selection. Reserve axis colors for spatial meaning.
- Use aligned rows, narrow dividers and consistent icon strokes. Avoid
  repeated cards, decorative gradients on controls, duplicate status text,
  dashboard counters and badges for information that never changes.
- Show a name in the hierarchy and editable values in the inspector.
  Keep asset revisions, internal IDs and provider details available on demand.
- Keep the window menu reachable if every tool moves elsewhere. Closing a
  tool cannot close the project or discard document history.
- Check keyboard and pointer access, split sizes, tab order, cancellation,
  floating windows, layout recovery and first-launch behavior. Include
  malformed preferences and a changed desktop in recovery checks.

## Perspective navigation

The [Unity flythrough](https://docs.unity3d.com/6000.0/Documentation/Manual/SceneViewNavigation.html)
and [Unreal camera controls](https://dev.epicgames.com/documentation/en-us/unreal-engine/viewport-controls-in-unreal-engine)
let an artist look around at eye level while moving with WASD. In the NGIN
perspective viewport hold right mouse to fly, use E and Q for altitude and
scroll to change speed. A brief readout shows metres per second. Hold Shift
before the right drag to orbit. Releasing without moving, flying or scrolling
opens a context menu. The originating window keeps the gesture until release,
Escape or loss of focus or capture.
For close work, ordinary zoom keeps the point on the focus plane beneath
the cursor in both perspective and orthographic views.

Hover help belongs to the window under the pointer. Disabled controls include
a reason. Double-click a hierarchy row to frame the object, an asset to
inspect the mesh, or a tab to maximize or restore its group. Shift+F10 opens
the same menu as a right-click at the pointer. Command arguments use stable
object and asset IDs, and a placement remains one undo step.

## Changing tasks

[Unity's saved workspace layouts](https://docs.unity3d.com/6000.0/Documentation/Manual/CustomizingYourWorkspace.html)
informed the two additional arrangements for landscape and render inspection.
NGIN keeps one explicit bookmark independently from the layout saved on
exit, so switching to another arrangement leaves the user's setup available.
Restoring it keeps the main window on the current monitor. Floating windows
are placed again at their own saved positions and reacquire their scale.
Tests exercise the minimum panel sizes at fractional scale and a negative
desktop origin. See [Microsoft's guidance on DPI changes](https://learn.microsoft.com/en-us/windows/win32/hidpi/high-dpi-desktop-application-development-on-windows).

## Terrain at two scales

The [Unreal sculpt workflow](https://dev.epicgames.com/documentation/en-us/unreal-engine/landscape-sculpt-mode-in-unreal-engine)
uses direct viewport strokes. Here the same world-space brush works on a
map and in perspective. A small elevation texture uses a northwest light
and contour intervals chosen by the map scale. See the [hillshade algorithm](https://pro.arcgis.com/en/pro-app/latest/tool-reference/spatial-analyst/how-hillshade-works.htm).
The texture updates when the source terrain, map position, scale or edits
change. Markers and playback move independently. Perspective hits march
the view ray for up to 2,048 m and refine the first detected crossing.
This can miss narrow features at a grazing angle. The map provides direct
access to those positions and to slopes hidden from the camera.

## Reusable groups

[Unity's instance overrides](https://docs.unity3d.com/6000.0/Documentation/Manual/PrefabInstanceOverrides.html)
keep local placement while propagating other source properties. Here the
inspector shows link actions only on an instance. A deliberate refresh
updates inherited properties. Revert and unlink each have a separate undo
step, and a missing source leaves the last working copy intact.

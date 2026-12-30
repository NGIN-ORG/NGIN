# Review the effects workspace

[Open the interactive study](effects-study.html) in a desktop browser from
the local checkout. On Windows, from the repository root, run

```powershell
Start-Process -FilePath (Resolve-Path .\docs\plans\m10\effects-study.html).Path
```

This is a self-contained interaction study. The scenes are illustrations of
two briefs for NGIN. Changes live in memory until reload. No project files,
network, plugins or graphics backend are needed.

## Two minutes with an effect

### 1. Find the cause of one spark

![Arc weld at tick 112 with the Spatter emitter selected](../../journal/m100/weld.png)

Select **Spatter** in **Arc weld**, press **S** on its row to isolate it,
then scrub the ruler. Set **Start tick** to 90 and step across the first
birth. The first 90 updates now have no spatter. Inspect the launch
speed and crosswind at a fixed tick. Toggle **Original** to compare at
that same instant. It locks edits until toggled again or dismissed with
Escape. Undo the change and turn off solo.

The lower lanes show occupancy relative to each emitter's capacity. The
vertical coloured bar is the start, the thin shared line is the playhead.
Select a lane to seek and select together. A hidden layer still simulates.
Solo affects visibility and leaves the other emitters' timing intact.

### 2. Change a curve without losing the subject

![Spillway with the opacity dependency graph and editable envelope](../../journal/m100/falls.png)

Select **Spillway → Falls → Graph**. Drag the peak rightward to keep
opacity low for longer, then switch to **Stack**. The same peak and gain
are still editable there. Move the playhead and compare with **Original**.
Select **Mist**, turn on **Bounds** and adjust its crosswind. **Overlap**
adds up approximate screen rectangles. Brighter regions identify places
to inspect for wasted work. Neither overlay measures GPU time.

The graph shows exactly one expression with a fixed topology. Opacity is
the gain times a smooth envelope over normalized age. Only the envelope
and gain can change. Keeping the time ruler and preview in place lets
someone diagnose one value without navigating a system-sized node canvas.

### 3. Find out why a full emitter looks sparse

![The spatter pool at 52 slots with missed births on the timeline](../../journal/m100/lost.png)

Return to **Arc weld → Spatter** with the original settings. Choose
**Budget** and reduce capacity to **52**. Use the capacity slider's arrow
keys for exact changes. At tick 112 the pool is full, 492 births have been
requested and 380 rejected. Over all 240 ticks it loses **819 of 1,056**.
The thin red segments locate the affected ticks. **Fit peak demand**
chooses 262 slots for this clip. The loss count drops to zero. Undo once
to get 52 slots back. The waterfall's history stays separate.

Play, pause, loop, start and single-step controls sit above the lanes.
Away from focused controls, Space toggles playback and arrows move one
tick. Shift with an arrow moves ten. Ctrl+Z and Ctrl+Y undo and redo.
Sliders provide keyboard alternatives to dragging the curve.

## What the numbers mean

The study precomputes four seconds of integer spawn credit at 60 Hz. At
each tick, expired slots are freed, then active emitters request births
using the accumulated credit. Each request owns stable random channels,
including rejected requests. Lifetime varies from 74% to 100% of the
setting, rounded to ticks. Peak demand is a second count without the cap
for this interval and this seed. State size assumes one 64-byte slot for
illustration. A production pool also needs scratch space, draw data and
potentially multiple frames in flight.

Positions are drawn from elapsed age in a 2D illustration. The speed and
wind controls establish the interaction and proposed units. Their mapping
to screen coordinates, the single bounce, the torch glow and water
compositing are artistic approximations. The smoke and splash emitters
are timed independently. Bounds approximate visible strokes in this view.
The [native Embers run](evidence.md) uses different rules and inputs.

## Changes for the proposed native tool

| Artist action | Native design to test |
| --- | --- |
| Open an effect from the asset browser | Double-click opens the preferred registered workspace. Right-click offers another compatible tool. Restore detached preview, panel sizes and the last focused field by document and view identity. |
| Add one emitter | Start with a simple burst and a preview. Search compatible modules by name or purpose. Show the unit, default, source and supported providers on hover and keyboard focus. Hide incompatible choices behind a filter with reasons. |
| Adjust a value | Support numeric entry, range, units, reset, keyboard nudging and one undo per drag. Escape cancels a preview. A right-click can expose a system parameter or open a graph. A double-click on a curve opens the larger editor. |
| Retiming and reuse | Drag a start or burst marker with tick snapping. Show the tail after emission stops. Separate loop range from effect duration. Show the consequences of editing a shared module, with a choice to create a local copy. |
| Debug unexpected behaviour | Step a named event, isolate a branch and jump from a rejected birth or invalid binding to the responsible emitter, stage and input. Show source and currently displayed cook revisions together if they diverge. |
| Review cost | Show capacity loss, culling, selected quality and fallback reason separately. Add GPU counters only where supported, with frame age and view name. Use text and a pattern for overload. Announce a summary on selection or pause. |
| Replace the workspace | A compact vendor inspector and the full timeline see one document history. Switch tools after a pending gesture. Commit or cancel visibly. Restore a missing tool's dock when it returns. A missing codec leaves source bytes untouched. |

The browser study deliberately omits file I/O, arbitrary wiring, docking,
3D navigation, real collisions and native command transport. The acceptance
test for each native edit is a matching command trace from a second tool
and an authorized agent. Use the [existing SDK guide](../../guides/ngin-editor-extensions.md)
as the baseline for what third parties can do today.

# Author a directed landscape

## Try a bend in Rowan Mere

Run from the checkout in PowerShell 7 on Windows. The first launch stages
the editor, Meadow preview and content. Use `-NoBuild` on subsequent launches
with unchanged binaries and assets.

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Mere -Api d3d12
```

The left view is the playable camera. The right dock is an overhead plan.
**Ctrl+8** returns to the terrain layout. Middle-drag pans the plan, the
wheel zooms around the pointer and **Ctrl+click** on the plan moves the
perspective camera. Right-drag and WASD fly. **B** toggles the same
landscape tools on the perspective view. **Brushes** returns to the
older terrain tools and camera keys. **Plan** switches back.

1. With **Road** selected, drag the square handle near the centre of the
   road from (0, −9) to (0, 0). The ring around the planted maple is its
   clearance. The overlap blocks **Apply**. The map shows the attempted
   change and the perspective view shows the committed world.
2. Drag the handle farther south to (0, 9). The old centreline stays on
   the plan for comparison. Check the original track in the lit view.
   **Before** and **After** compare the entire proposed landscape.
3. Choose **Why?** and click near (2, 8). The route clears vegetation
   even where the habitat would support it. The cross shows the sampled
   point. A small ring indicates the candidate in that signed 4 m cell.
   **Rules** shows the selected habitat's upstream values.
4. **Enter** or **Apply** accepts all proposed changes in one undo step.
   **Escape** cancels a drag and then the proposal. **Ctrl+Z** undoes an
   applied change. Only **Ctrl+S** saves the document. Use a new world
   to experiment without changing the checked-in scene.

## Start a separate world

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Blank -World Northwater -Api d3d12
```

The first invocation creates
`Examples/Engine.Meadow/content/kit/world-Northwater.scene.json` with a
fresh identity, level base and no authored layers. Procedural tree candidates
can still occupy the base. Repeat the command with the same name to reopen
it. Names start with an ASCII letter and contain up to 48 letters, digits,
underscores or hyphens. The new file uses Meadow's pack and preview.
It remains a separate scene until registered for staging or cooked explicitly.

Choose a tool, then click the central parameter to cycle its fields.
Use **−** and **+** to adjust the displayed field. The plan reads X
left-to-right, Z top-to-bottom. Distances and elevations are in metres.

| Tool | Workflow |
| --- | --- |
| Land | Cycle base terrain with **Type**. Set seed and relief separately. A seed change preserves authored placements. |
| Shape | Click or drag a stamp. **Type** cycles raise, smooth, flatten, erode, soil, rock and grass. Use negative height to lower ground. The first flatten stamp samples the terrain. |
| Road | **New** starts a route. Place at least two points. Select a handle and use **Insert** to add the next point after it. Adjust width, shoulder, crossfall, grade, conformance or permission to cross water. Grade limits apply to explicit elevations. |
| River and Lake | Sketch downstream, or outline at least three lake corners. Set elevation, bank width and outlet. An outlet must meet another reach at or below the terminal water level. |
| Habitat | Click to create, drag a centre to move. Choose a stand, clearing or fern patch with **Type**. Adjust radius, density, falloff, moisture, spacing, age and priority. |
| Rules | Choose a habitat or inspect a site first. **Preset** cycles threshold, smoothstep and the base habitat formula. Select a row or choose **Next**. **Change** switches between compatible operations. Input selectors only point to earlier rows. The last row is the habitat score before route and protection exclusions. |
| Why? | Inspect the surface and the canopy candidate separately. The two numbers on the tree line are probability and candidate threshold. **Keep tree** promotes the exact accepted site and suppresses its procedural twin. **Protect** reserves the ground at the selected hierarchy object. |

To move a kept tree, apply its proposal, choose **Brushes** and **Move**.
The tree's protection moves with it. Its original site stays suppressed.
The red rings mark protected ground or trees. Resolve blocked changes
before applying. A scene change outside the proposal invalidates it.

## Automate the same changes

See the [command host](ngin-editor-automation.md) for the envelope, pairing
and grants, and the [MCP guide](../../Tools/NGIN.Editor/docs/mcp.md) for
discovery. The following is the argument object for `scene.landscape.preview`
on an unmodified Rowan Mere.

```json
{
  "edits": [
    {"operation":"moveAnchor","route":"120","anchor":"3","x":0,"z":9}
  ]
}
```

Use decimal strings for 64-bit IDs, and JSON integers for graph node IDs
and signed home cells. Each batch accepts 1–64 operations under the host's
request size limit. A rejected batch publishes no edits. A remote draft
is owned by its client, expires after 60 seconds and is cancelled on
disconnect. Supply the returned revision and a fresh request ID for each
new write. Local pointer drafts block remote writes until resolved.

| Command under `scene.landscape.` | Grant and purpose |
| --- | --- |
| `inspect` | Read. Inspect world identity and layer contents. Use `offset` and `limit` to page each layer. |
| `explain` | Read. Pass `x` and `z`. Returns surface masks, route clearances, rule values, and the canopy candidate with its own position and reason. |
| `preview`, `diff` | Edit to preview, read to inspect pending remote changes. Diff includes ordered before and after records. |
| `commit`, `cancel`, `apply` | Edit. Resolve a remote preview or apply an ordered batch immediately. One undo step for any changed batch. |
| `remove` | Destructive. Specify `layer` and `id`. An `anchor` also needs its owning `route`. A `suppression` uses `cellX` and `cellZ`. Removing a `replacement` removes the promoted tree and releases its original site. |

`create` adds a world to a scene without one. `terrain` patches that
same ID. Use `route`, `profile`, `addAnchor`, `moveAnchor`, `sculpt` and
`zone` to author layers. `rules` replaces a zone's ordered graph with up to
32 scalar nodes in rule version 1. `copyRules` copies the graph from
`source` to `zone` without changing the receiving habitat parameters.
`keep` and `suppress` take a candidate's home cell. `protect` takes the
subject's ID, radius and `fixed` flag. Use `fixed:true` for scene objects.
`scene.save` requires the separate save grant.

### Reproduce a second world

With the standalone editor built, this command starts from empty v1
documents, authors the same landscape twice through the public host,
checks an invalid bend, reopens each document and compares the bytes.
It writes the verified scene only if the optional output is new.

```powershell
python Tools/NGIN.Editor/tests/WorldReplay.py `
  --editor build/editor-win/NGIN.Editor.exe --pack build/editor-win/content.ngap `
  --out Examples/Engine.Meadow/content/kit/world-Replay.scene.json
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Blank -World Replay -Api d3d12
```

For reproducible native review images, supply `--terrain-layout`,
`--terrain-tool road --terrain-at 0 -9 --terrain-drag 0 9` and
`--capture bend.ppm` to the windowed editor executable with its normal
scene, pack and preview library. The offscreen drag sends actual pointer
input and keeps the proposal unsaved. Try `--terrain-tool rules
--terrain-at 7 11` without the drag for the fern graph.

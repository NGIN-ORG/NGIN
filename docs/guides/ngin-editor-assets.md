# Edit materials, meshes and collision

Launch the [Windows editor](../../Tools/NGIN.Editor/README.md) from the
repository root in PowerShell 7.

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Meadow -Api d3d12
```

Select **Latch gate** in the hierarchy. Object 1 uses mesh 109. Choose
**Material**, **Graph** or **Mesh** below the tint controls in the Inspector.
The same pages are available from **F1** through `assets.material`,
`assets.graph` and `assets.mesh`. **Object** returns to the scene controls.
Double-click a mesh in **Assets** to inspect it directly, even when the
selected scene object uses a different mesh. The equivalent command is
`assets.open` with a decimal mesh ID, for example `{"mesh":"109"}`.

Asset edits affect **every use of the mesh** in the current document. Use
the object tint for a single instance. Try a roughness edit and compare the
neutral material swatch with the gate in the scene. The swatch approximates
the surface under fixed lighting, independently of object tint and the
active renderer. A successful edit replaces the in-memory pack. Failed
graph evaluation, collision fitting or pack validation leaves the previous
preview and undo history intact.

## Edit a surface

Use the minus and plus controls to step values or cycle choices. Amber
marks an override. The middle reset control restores the inherited value
for a whole parameter, including all three channels of an RGB parameter.

On **Graph**, add a scalar input, adjust its value, then find **Roughness**
in the outputs and cycle the binding to that node. The effective value
appears in **Material**. To edit it there again, reset the binding to
**Source**. The graph page lets you create scalar and RGB constants, blend,
scale, invert and add values. Cycle the input rows to rewire operations.
Disconnect references before removing a node with the middle control.

The graph resolves values on the CPU when editing or reimporting. A graph
can drive several inputs on the current material templates. Rendering uses
the existing shaders. Foliage backlighting is fixed in the stock shader.
There is no per-pixel program generation or arbitrary shader code.

### Set exact values with commands

Examples below are the `arguments` payloads for the
[editor command host](ngin-editor-automation.md). Pass IDs as decimal
strings. Use the usual document, revision and request ID on writes.
A paired client needs the edit grant to modify recipes and the save grant
to save or export them. Read commands work without either grant.

`material.set` merges named overrides. For example, set the gate's surface
before adding a wear graph.

```json
{
  "mesh": "109",
  "values": {
    "template": "standard",
    "baseColor": [0.88, 0.96, 0.78],
    "roughness": 0.46,
    "metallic": 0.04
  }
}
```

| Parameter | Value |
| --- | --- |
| `template` | `standard`, `foliage`, `unlit` |
| `baseColor`, `emission` | RGB arrays. Base channels range from 0 to 1, emission from 0 to 65504 |
| `alpha`, `roughness`, `metallic`, `occlusion`, `cutoff` | Scalars from 0 to 1 |
| `normalScale` | Scalar from 0 to 8 |
| `scaleU`, `scaleV` | Positive UV multipliers up to 1024 |
| `texture`, `normal`, `orm` | Existing texture IDs in this pack. Use `"0"` to remove a normal or ORM map |

`material.graph` replaces the whole graph in one undoable operation. This
example reduces the effective roughness to approximately 0.359.

```json
{
  "mesh": "109",
  "graph": {
    "nodes": [
      {"id": "wear", "op": "scalar", "value": 0.22},
      {"id": "remaining", "op": "invert", "inputs": ["wear"]},
      {"id": "finish", "op": "multiply", "inputs": ["remaining", "$roughness"]}
    ],
    "outputs": {"roughness": "finish"}
  }
}
```

Each of up to 64 nodes has a unique ID of 1–48 ASCII letters, digits,
underscores or hyphens. Inputs reference another node or a numeric
parameter like `$roughness` after overrides and before graph bindings.
Validation includes unused nodes. Outputs must match the target type.

| Operation | Inputs |
| --- | --- |
| `scalar`, `color` | A numeric or RGB `value` |
| `invert` | One value, subtracted from 1 |
| `add`, `multiply` | Two values of the same type |
| `scale` | RGB and a scalar |
| `mix` | Two values of the same type and a scalar weight |

Run `material.inspect` with `{"mesh":"109"}` to see source parameters,
overrides, graph, intermediate values, resolved parameters, texture IDs,
map size and usage. Optional `search` filters intermediate values by node
ID substring. Use `material.reset` with `{"mesh":"109","field":"graph"}`
to remove the graph. Use a parameter name to reset one override or `all`
to clear the material recipe while keeping the pivot and collision.

## Inspect geometry and test passage

**Mesh** shows geometry measurements, topology and UV warnings, meshlet
counts, LOD triangle counts and maximum error. Shorter meshlet chains
keep their final level when estimating coarser triangle counts.
`mesh.inspect` with `{"mesh":"109"}` returns the full report. Set a pivot
in local metres with `mesh.pivot` and `{"mesh":"109","pivot":[0,0,0]}`.
The cook subtracts this offset from vertex positions. The scene's object
transforms remain unchanged.

Choose **Fit** for a shape to overlay the proxy on the mesh. Click the
active option to remove collision. For a single automatic fit, compare
clearance at source vertices and triangle centroids with the intended
openings. Use **Test passage** to raycast or sweep a capsule through the
centre along local +Z, then examine the trace and contact normal. The
overlay has a line budget. Queries use the complete proxy.

`mesh.collision` replaces the entire recipe. Try
`{"mesh":"109","recipe":{"kind":"box","moving":true}}`. Options include
`box`, `sphere`, `capsule`, `hull`, `compound`, `triangles`, `custom` and
`none`. Use triangles for static concave geometry. Moving bodies reject
triangle proxies. Try `compound` with a `maxHulls` and `maxVertices`
budget for a moving concave shape.

Use **Custom** to place, resize and remove individual primitives. This
example builds two posts with a clear passage between them.

```json
{
  "mesh": "109",
  "recipe": {
    "kind": "custom",
    "parts": [
      {"kind": "box", "id": "7", "a": [-2, 0, -0.5], "b": [-1, 4, 0.5]},
      {"kind": "box", "id": "8", "a": [1, 0, -0.5], "b": [2, 4, 0.5]}
    ]
  }
}
```

Use 1–64 parts with distinct positive IDs. A box takes corners `a` and
`b`, a sphere takes centre `a` and `radius`, and a capsule takes endpoints
`a` and `b` plus `radius`. Parts can override `layer` (bitmask, default 1),
`trigger` (default false) and `enabled` (default true).

Run `mesh.query` to sweep between the posts. Coordinates are local metres.
`delta` is a displacement. Move both endpoints to X = 1.5 to hit part 8.

```json
{
  "mesh": "109",
  "origin": [0, 0.3, -1],
  "end": [0, 1.7, -1],
  "radius": 0.3,
  "delta": [0, 0, 2]
}
```

Omit both `end` and `radius` for a ray. Set `mask` or `triggers` to filter
the query. A hit includes the part ID, fraction, point and normal.

## Keep the edits

While an asset page is active, **Ctrl+Z**, **Ctrl+Y** and **Ctrl+S** target
asset history and recipes. Return to **Object** to use scene history and
save the scene. The command equivalents are `assets.undo`, `assets.redo`
and `assets.save`. `assets.status` reports pending edits, history, target,
diagnostic and inspector rows. Use `assets.adjust` with a zero-based `row`
and a `direction` of -1, 0 or 1 for the left, centre or right control.

- **Save** writes a versioned sibling such as
  `alder.scene.json.recipes.json`. Reopening the scene loads those recipes.
  Save refuses to overwrite a recipe file changed outside the editor.
- **Ctrl+R** (`assets.reload`) reloads the pack from disk. **Ctrl+Shift+R**
  (`assets.reimport`) cooks available project inputs in memory. Stable mesh
  and texture IDs allow overrides to survive both operations. Missing
  targets or incompatible data reject the replacement.
- **Bake** (`assets.bake`) exports the current values, including unsaved edits,
  to `alder.scene.json.baked.ngap` and one file such as
  `alder.scene.json.109.ngcl` per configured collider. Move previous exports
  before baking again. The editor refuses to overwrite them. Keep collision
  files with their matching mesh revisions. Load the baked pack through
  the [ordinary asset API](ngin-assets.md) and validate a collision file
  with `NGIN::Assets::ReadCollision`. Baking leaves the scene, source pack
  and project staging definitions unchanged.

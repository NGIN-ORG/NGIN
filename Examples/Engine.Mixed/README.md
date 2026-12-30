# Mosslight Island

Two cameras share a small floating island. The left shows the lit mesh
pipeline and the right replaces its lighting shader with face normals and
adds an outline pass. Both draw the fox and translucent ember moths from
[Mosslight](../Engine.Woodland/) over their own camera projections.

![Two camera views of the island, lit on the left and outlined normals on the right](island.png)

## Edit and play

```powershell
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Mixed -Api d3d12
```

In the hierarchy, select **Plank bridge** to move the entire group or edit
one plank. The editor uses a single perspective view so picking and gizmos
track the geometry. **F5** runs the two animated orthographic views with
the player controls below. **F7** pauses simulation, **F6** steps and
**Esc** or **F5** returns to the layout.

The [island scene](content/island.scene.json) stores all 232 mesh instances
and 16 parent transforms. The fox tracks its first contact patch, object
10. The player animates water from rest poses 100–106, 200–205, 210–215
and 220–225. Camera orbits and moth paths remain part of the demo.
After saving, pass `--scene Examples/Engine.Mixed/content/island.scene.json`
to a staged player to see edits immediately.

## Run

From the repository root, with the [native prerequisites](../../docs/contributing/building-ngin.md)
and `ngin` on PATH, run the [product](../Engine.Mixed.nginproj).

```sh
ngin run --project Examples/Engine.Mixed.nginproj --configuration Release --output build/players/Engine.Mixed -- --vulkan
```

Press **N** to switch the right view between normals and lighting, **O** for
outlines, **S** for both sprite overlays, **Space** to pause motion and **I**
to inspect the next frame in the terminal. **Escape** exits. Use `--lit`,
`--no-outline` or `--no-sprites` to choose the opening state. On Windows,
`--d3d12` selects Direct3D.

Press **M** for the GPU meshlet inspector, **D** to toggle overdraw and
**L** to toggle level colors. Up and Down double or halve the pixel error
budget. Press **N** to return to the normals comparison. The left view
continues to use ordinary indexed drawing. In the inspector, **I** also
prints visible patch counts, levels and indirect draw counts for the
blocks and trees separately.

From `build/players/Engine.Mixed/stage` use the commands below for offscreen
tests and capture. On Windows add the `.exe` suffix.

```sh
bin/Engine.Mixed --verify --inspect --validation
bin/Engine.Mixed --capture island.ppm
bin/Engine.Mixed --lit --no-outline --capture lit.ppm
bin/Engine.Mixed --meshlets --inspect --capture levels.ppm
bin/Engine.Mixed --overdraw --no-sprites --capture overdraw.ppm
```

`--inspect` reports the submitted view count, instance and draw totals,
per-frame upload bytes, scheduled dependencies, transient texture lifetimes
and GPU pass intervals when timestamps are supported. The view and draw
counts cover the cooked pipelines. The pass listing also includes the
host's fullscreen passes. Payload sizes assume the four-byte RGBA8 and D32
targets used here. Peak live bytes count logical textures per scheduled
pass. Physical bytes count each slot once, excluding driver alignment,
resident geometry and staging. All passes run on the graphics queue.

## Composition

The [manifest](../Engine.Mixed.nginproj) lives at the common asset root
so portable action paths stay inside it. Source conventions are disabled
and only `Engine.Mixed/src` compiles. The cook uses the original tree and
palette from Engine.Scene, selected frames and the atlas from
Engine.Woodland, a unit block and a white texel. The example runs from its
own pack. Neither sibling executable is required.

[Island.cpp](src/Island.cpp) poses the world snapshot for both cameras.
The [comparison package](../../Packages/NGIN.Renderer.Comparison/README.md)
submits two independent 512×576 targets to the
[renderer](../../docs/guides/ngin-renderer.md). N selects between the
prewarmed standard pipeline and `Create3DWithFragment` with the offline
[normals variant](../../Packages/NGIN.Renderer.Comparison/shaders/Normals.ps.hlsl).
In lit mode both cameras use one `AddViews` call. The
[outline](../../Packages/NGIN.Renderer.Comparison/shaders/Outline.ps.hlsl)
runs before the two 2D views so it leaves the sprite artwork untouched.
The renderer composites the views and executes the graph. The host presents.

The two cameras have separate logical depth targets. Their disjoint
lifetimes allow the graph to recycle one physical depth allocation.
This example has no temporal filter or shared camera history. The sprites
are screen overlays anchored to projected world points. They do not write
or test scene depth. The comparison host waits for each submitted frame
to simplify measurement and readback. The preview is a Vulkan capture
encoded as PNG.

## GPU meshlet inspector

The optional [meshlet path](../../docs/guides/ngin-renderer.md#opt-in-to-gpu-meshlet-selection)
builds the two tiny source meshes into patches during setup and shares
one reversed-Z depth target across the two GPU pipelines. Level zero is
green, level one orange and coarser levels purple. Use `--no-lod-color`
to keep the original materials. At the opening 12-pixel threshold the
Vulkan capture produced two indirect draws for 217 block patches and
three draws for 30 tree patches.

Overdraw renders the same visibility choices without depth rejection.
Amber intensity accumulates with each covered surface. Disable sprites to
inspect only geometry. The screenshot below came from D3D12.

![Amber overlap of trunks, foliage, bridge and ground on the right](overdraw.png)

## Focused checks

After staging the editor, player and preview in the default locations, run
`python -I Examples/Engine.Mixed/TestEditor.py d3d12` and repeat with
`vulkan`. The test inspects the editor capture for island pixels, switches
the live comparison through each mode, then moves the bridge in a temporary
copy and checks that the saved edit changes the standalone render.

```sh
cmake -S Examples/Engine.Mixed -B build/mixed -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_MIXED_WINDOW=ON -DNGIN_MIXED_VALIDATION=ON
cmake --build build/mixed
ctest --test-dir build/mixed --output-on-failure --no-tests=error
```

Use `-DNGIN_MIXED_SOFTWARE=ON` or `--allow-software` for software Vulkan.
`--verify` compares readbacks after switching lighting, bypassing outlines,
removing sprites and advancing time. Only right-hand pixels may change when
changing its lighting or outlines. Returning to the original snapshot must
restore every pixel. Full-resolution GPU meshlet draws must match the
regular lit pipeline pixel for pixel, including across the shared depth
target. Desktop tests present twelve frames per API.

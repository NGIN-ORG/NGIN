# Mosslight Island

Two cameras share a small floating island. The left shows the lit mesh
pipeline and the right replaces its lighting shader with face normals and
adds an outline pass. Both draw the fox and translucent ember moths from
[Mosslight](../Engine.Woodland/) over their own camera projections.

![Two camera views of the island, lit on the left and outlined normals on the right](island.png)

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

From `build/players/Engine.Mixed/stage` use the commands below for offscreen
tests and capture. On Windows add the `.exe` suffix.

```sh
bin/Engine.Mixed --verify --inspect --validation
bin/Engine.Mixed --capture island.ppm
bin/Engine.Mixed --lit --no-outline --capture lit.ppm
```

`--inspect` reports the submitted view count, instance and draw totals,
palette upload bytes, scheduled dependencies, transient texture lifetimes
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

[Island.cpp](src/Island.cpp) builds an immutable snapshot for each frame.
[Frame.cpp](src/Frame.cpp) submits two independent 512×576 targets to the
[renderer](../../docs/guides/ngin-renderer.md). N selects between the
prewarmed standard pipeline and `Create3DWithFragment` with the offline
[normals variant](shaders/Normals.ps.hlsl). In lit mode both cameras use
one `AddViews` call. The [outline](shaders/Outline.ps.hlsl) runs before
the two 2D views so it leaves the sprite artwork untouched. The host
composites the views, compiles the graph and owns submission and presentation.

The two cameras have separate logical depth targets. Their disjoint
lifetimes allow the graph to recycle one physical depth allocation.
This example has no temporal filter or shared camera history. The sprites
are screen overlays anchored to projected world points. They do not write
or test scene depth. The comparison host waits for each submitted frame
to simplify measurement and readback. The preview is a Vulkan capture
encoded as PNG.

## Focused checks

```sh
cmake -S Examples/Engine.Mixed -B build/mixed -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_MIXED_WINDOW=ON -DNGIN_MIXED_VALIDATION=ON
cmake --build build/mixed
ctest --test-dir build/mixed --output-on-failure --no-tests=error
```

Use `-DNGIN_MIXED_SOFTWARE=ON` or `--allow-software` for software Vulkan.
`--verify` compares readbacks after switching lighting, bypassing outlines,
removing sprites and advancing time. Only right-hand pixels may change when
changing its lighting or outlines. Returning to the original snapshot must
restore every pixel. Desktop tests present twelve frames per API.

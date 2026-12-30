# Comparison renderer

Add `NGIN.Renderer.Comparison` version `0.1` to a product's `Uses` section.
This optional pipeline combines the regular 3D, sprite and meshlet pipelines
with a named shader bundle for comparing a scene across two cameras.

1. Construct [Frame](include/NGIN/Renderer/Comparison.hpp) with a graphics
   device, output format, cooked pack, the mesh and sprite ID lists and a
   meshlet instance capacity per mesh. Uploads and partitioning complete
   during construction. Capture requires RGBA8 output.
2. Fill `Scene::terrain` with the shared mesh instances and supply two
   `View` records. Each holds a world matrix for projection, a separate
   sprite projection and ordered overlay instances.
3. Use `Present` with an acquired image, `Capture` for 1024×576 readback,
   or `DrawView` for a color-attachment subrectangle. Split mode letterboxes
   two 512×576 views. `Settings::singleView` uses just the first camera
   and draws at the embedded viewport resolution.

The inspector supports lit, normals, meshlet level and additive overdraw
views. Outlines precede the optional sprite overlay. `inspect` prints
render graph and meshlet counts and GPU timestamps where available. This
diagnostic pipeline waits for each submitted graph to finish.

[Mosslight Island](../../Examples/Engine.Mixed/README.md) supplies a scene,
camera animation, controls, editor provider and tests.

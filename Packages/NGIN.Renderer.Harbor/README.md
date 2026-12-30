# Harbor renderer

Select `NGIN.Renderer.Harbor` version `0.1` in the product's `Uses` section.
The package exports its own `HarborShaders` bundle and includes no example
scene generator, camera path, window code or disk cache. The application
supplies a device, static geometry and the current set of material textures.

* Construct [Renderer](include/NGIN/Renderer/Harbor.hpp) with a
  [Scene](include/NGIN/Renderer/HarborScene.hpp) and a shadow-map side
  length. Vertex tints are sRGB. Supply indexed opaque triangles first,
  followed by water triangles. Both runs must be nonempty. The split
  `shadowIndexCount` counts indices. Partitioning and mesh upload happen
  at construction.
* Set `Frame::camera` to an eye and target, with Y up, and provide seconds,
  a sun shadow switch and the tangent of half the vertical field of view.
  The GPU culls spatial groups for the main camera. Reflections and the
  moving sun use the complete opaque run. The water plane is Y = 0 and
  the default sun projection covers a 46 m square centered around (0, 5, 0).
* Bind eight RGBA detail textures in the order of the first eight `Surface`
  values. Channels hold light modulation, two signed slope components
  encoded into [0,1] and roughness. The host owns texture residency and
  must make the resources available in fragment-read access before use.
* `Present` records to an acquired swapchain image. `DrawView` takes an
  existing color attachment and a viewport in physical pixels. It
  preserves pixels outside that rectangle and leaves the target in
  color-attachment access. `Capture` returns offscreen RGBA and the GPU's
  visible group count, and requires at least one visible group. Call
  `Drain` before swapchain teardown or replacing the renderer.

See [Porto Lume](../../Examples/Graphics.Harbor/README.md) for a procedural
coastline, a streaming material cache and the camera flythrough used by the
player and the editor's play mode.

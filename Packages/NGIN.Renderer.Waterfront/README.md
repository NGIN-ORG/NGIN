# Waterfront

Select `NGIN.Renderer.Waterfront` version `0.1` in a product's `Uses` section.
The [public API](include/NGIN/Renderer/Waterfront.hpp) accepts a graphics
device and an indexed triangle mesh. It has no dependency on gameplay,
the editor or the Pier 07 project. Its named shader bundle can coexist
with another pipeline in the same process.

* Each vertex supplies world XYZ plus a motion ID, normal XYZ plus a
  `Surface` number and linear RGB. Motion 0 is stationary, 1 slides a
  panel 2.08 m along negative X with `Pose::opening`, 2 follows the hanging
  light and higher IDs bob at different phases.
* `Model::opaque` is the index count through the opaque run.
  `Model::surfaces` includes the next run of horizontal wet paving and
  sea. Remaining triangles draw as blended XY panes. Set both boundaries
  to the full index count for an opaque-only scene.
* Set the camera, vertical half-FOV tangent, frame time, wetness, reflection
  levels and three optional fixtures on `Pose`. Each fixture holds XYZ,
  radius, linear RGB radiance and range. The swinging pendant can cast a
  shadow. Set the constructor's reflection divisor to 1–4 to choose planar
  resolution. This pipeline renders both planar views every frame.
* The default lighting is outdoors. `Pose::workshop` opts into a fixed
  workshop entrance on Z = 0, background lights and analytic bounce.
  `workshopBench` supplies the bounce center and gain. This preset assumes
  the doorway and window dimensions in [Lamp.hlsli](shaders/Lamp.hlsli).
* Set the display directory to the staged AgX and ACES tables. Use `Draw`
  for presentation, `DrawView` for a color-attachment subrectangle or
  `Capture` for offscreen readback. Drain before replacing a live renderer.

[Pier 07](../../Examples/Engine.Quay/README.md) provides the example mesh,
lighting preset, stage manifest, editor adapter and validation routes.

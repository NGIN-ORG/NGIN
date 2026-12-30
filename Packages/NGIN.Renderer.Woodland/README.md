# Woodland renderer

Select `<Package Name="NGIN.Renderer.Woodland" Version="0.1" />` in
a project's `<Uses>`. The provider exports `NGIN::Renderer::Woodland` and
links its own `WoodlandShaders` bundle. No project, platform window,
game loop, editor or audio module is required.

Include `<NGIN/Renderer/Woodland/Geometry.hpp>` and
`<NGIN/Renderer/Woodland/Renderer.hpp>`. Supply geometry in metres via
`Geometry::Build<false>(reserve, emit)`. The emitter receives a triangle
sink, its context and an optional pointer for tagging triangle ownership.
`Build<true>` retains these IDs for layered diagnostic captures.

Set `wilderness` and `generate` together to enable page streaming. This
profile uses 16 m cells with a four-by-four authored center. The callback
runs on worker threads with the loaded landscape snapshot. Keep the
function loaded until renderer teardown. Emit each requested detail
level into its supplied sink without touching mutable game state.
Static and voxel geometry can omit the callback.

Load the geometry once. Pass a borrowed `Frame` to `Present` for a
swapchain or `Preview` for a rectangle within an existing color attachment.
Both draw the optional HUD. Call `Drain` before destroying the view.
See [Briar's mesh adapter](../../Examples/Engine.Forest/src/Mesh.hpp)
and [preview provider](../../Examples/Engine.Forest/preview/Preview.cpp)
for a working project and its shader material IDs.

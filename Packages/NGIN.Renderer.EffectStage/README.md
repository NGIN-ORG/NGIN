# Effect stage

Select **NGIN.Renderer.EffectStage** in any product's Uses. The package
owns the stage renderer and a named offline shader bundle. It depends
on the effect runtime, particle layer and graphics API. It has no scene
file, player, editor or example dependency.

```cpp
#include <NGIN/Renderer/EffectStage/Canvas.hpp>

namespace Stage = NGIN::Renderer::EffectStage;
Stage::Shot shot{};
shot.scene = 1; // Spillway
Stage::Canvas canvas(gpu, width, height, format, shot.split);
canvas.Render(program, instance.State(), shot, target, initialAccess, false);
```

Feed a validated effect program and its own fixed-tick frame. The five
procedural backdrop indices are weld bench (0), spillway (1), seeds (2),
dust (3) and blast chamber (4). The default output sorts HDR particle
samples. Set `half` for half-resolution mist, `glass` for one analytic
sheet, `flat` for an orthographic plane, or `split` for two perspectives.
The grid, baked and flipbook smoke studies use a fixed eight-metre cube
and four seconds of data. Recreate the canvas when changing the program
used by the baked views, image format, view size or split setting. Use
`NGIN.Renderer.Effects` directly for particles over a project's own HDR
and depth buffers.

The renderer submits to the graphics queue. Keep resources alive through
`Last()`. With `present = false` it leaves the target as ColorAttachment
unless a capture buffer was supplied. For a subview, pass ColorAttachment
on entry and set the trailing viewport rectangle in target pixels.
Create the canvas at that rectangle's size. An optional view override
supplies the eye, basis and lens of the primary view. The camera's tick,
aspect and depth conventions remain stage-owned.

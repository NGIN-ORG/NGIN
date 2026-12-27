# NGIN.Engine

The experimental engine package runs a fixed-step simulation without a
window or GPU. It links the Foundation component of NGIN.Base. Applications
choose which static plugins to register and when to activate them.

## Run a simulation

Declare `NGIN.Engine` version `0.1` under `Uses` or link `NGIN::Engine`
in a native test. The complete [forest example](../../Examples/Engine.Forest/)
passes the current terrain into both plugins and reads the resulting body and
particle spans for rendering.

```cpp
#include <NGIN/Engine/Engine.hpp>

int main()
{
    using namespace NGIN::Engine;
    Physics physics;
    Particles particles;
    Runtime runtime;
    particles.SetSource(&physics);
    if (!runtime.Register(physics) || !runtime.Register(particles) ||
        !runtime.SetEnabled("Physics", true) || !runtime.SetEnabled("Particles", true))
        return 1;

    if (!physics.Throw(Vec3{0, 3, 0}, Vec3{1, 0, -4})) return 2;
    for (int frame = 0; frame < 60; ++frame) runtime.Advance(1.0 / 60.0);
    return runtime.TickCount() == 120 ? 0 : 3;
}
```

## Plugin lifecycle

Derive from [Plugin](include/NGIN/Engine/Runtime.hpp) and implement a stable
name and a fixed-step `Tick`. The runtime borrows plugin instances. Declare
plugins before their runtime so that they remain alive through reverse-order
shutdown. Registration accepts up to 32 unique names and rejects a plugin
that belongs to another runtime. Register dependencies before their consumers
to rule out cycles. Names and dependency lists must remain stable.

Plugins start disabled. Enable prerequisites before their consumers and
disable consumers before prerequisites. Invalid transitions return false
without changing the active set. Repeating the current state succeeds without
calling lifecycle hooks. A failing `Start` must clean up its own partial work.
Use one thread for registration, activation, advances and data access.
Change the active set between calls to `Advance`. A lifecycle or tick callback
cannot recursively advance or reconfigure the runtime.

Each tick visits enabled plugins in registration order. At 120 Hz the runtime
runs up to 16 ticks per call, keeps fractional time and records excess whole
time in `DroppedSeconds()`. Nonpositive or nonfinite deltas are ignored.
`Reset()` clears timing and resets active plugins in registration order.
Replays should supply the same tick inputs on the same build. Different
platforms may produce different floating-point results.

## Physics and particle limits

[Physics and Particles](include/NGIN/Engine/Engine.hpp) use metres and a
positive Y up axis. The optional terrain callback must return finite heights
without throwing. Its context must remain valid during the simulation. The
default terrain is a horizontal plane at Y zero.

- Physics accepts 32 equal-density spheres with radii from 0.02 to 10 metres.
  A throw fails when stopped, full or given invalid input. Bodies expire
  after 12 simulation seconds. The solver uses gravity, sphere pair impulses
  and height-field contacts with a sampled surface normal. It subdivides
  fast travel up to 16 times per tick. Very thin features or extreme speeds
  can still tunnel. Vertical voxel faces, overhangs, mesh contacts and
  persistent stacks need a more general collision provider.
- Particles maintain 112 camera-local fireflies and up to 144 short-lived
  sparks. Set the observer position with `SetOrigin`. Connect an optional
  physics source before activation for impact bursts. Register it first in
  the same runtime so particles see the current tick's impacts. Disabling
  physics leaves the fireflies and existing sparks active.
- Stopping either plugin clears its own data. Read spans only until the next
  mutation. The runtime and both plugins use bounded storage and allocate no
  heap memory while stepping.

## Verification

Run the headless tests from the workspace root.

```sh
cmake -S Packages/NGIN.Engine -B build/engine-runtime -G Ninja -DNGIN_ENGINE_BUILD_TESTS=ON -DNGIN_BASE_BUILD_COMPONENTS=Foundation -DCMAKE_BUILD_TYPE=Release
cmake --build build/engine-runtime --target NGINEngineTests
ctest --test-dir build/engine-runtime --output-on-failure --no-tests=error
```

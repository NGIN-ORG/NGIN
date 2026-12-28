# Simulate a scene with NGIN.World

Use the [NGIN.World package](../../Packages/NGIN.World/NGIN.World.nginpkg)
to instantiate a [scene document](../../Packages/NGIN.Scene/include/NGIN/Scene/Document.hpp)
as a fixed-step simulation. An application can consume a snapshot directly
or pass its contents to a renderer. The package has no graphics, window or
application host dependency.

```xml
<Uses>
  <Package Name="NGIN.World" Version="0.1" />
</Uses>
```

## Instantiate and advance

```cpp
#include <NGIN/World/World.hpp>

NGIN::World::World world(document);
if (world.SetVelocity(1, NGIN::Math::Vector3D{3, 0, 0}))
{
    world.Advance(1.0 / 30.0);
    auto snapshot = world.Extract();
}
```

The constructor checks the document hierarchy and throws
`std::invalid_argument` for invalid input. If assets are available, first
call `NGIN::Scene::Validate(document, &pack)` to check mesh references.
Each world owns its runtime data and can outlive the authored document.
Access a given world from one thread at a time.

Each world has one [ECS Simulation](../../Dependencies/NGIN/NGIN.ECS/docs/Simulation.md).
ECS accumulates elapsed seconds and runs the velocity system on its 60 Hz
fixed schedule. `Advance(seconds)` returns the number of fixed updates, up to
eight per call. `BacklogSeconds()` includes fractional time and pending whole
ticks. Pass zero to drain pending ticks without adding time. Negative and
non-finite deltas throw `std::invalid_argument`.

`SetPaused(true)` makes `Advance` ignore new elapsed time and retain the
existing backlog. `Step()` runs exactly one fixed update, preserving pause
state and pending time. `Tick()` counts completed fixed updates starting
from zero. Apply replay inputs before each `Step()` for exact tick timing.

## Edit and extract

Edits address stable scene IDs. ECS entity handles stay private to their world.
Make edits between simulation calls.

- `SetVelocity(id, metresPerSecond)` sets the rate of change of the local
  translation in parent space. It returns false for missing objects or
  non-finite velocities.
- `LocalTransform(id)` copies the current pose relative to its parent, even
  for transform-only nodes. Missing or destroyed IDs return an empty result.
- `Reparent(id, parent)` preserves the current world pose and leaves the
  velocity in parent space. Use zero to detach. Missing IDs, cycles and
  non-invertible destination transforms return an error before the edit.
- `DestroySubtree(id)` removes the object and all descendants immediately.
  It returns false if the ID has already disappeared.

After each fixed update commits, the world propagates double-precision
affine transforms in parent-first order using
[NGIN's coordinate conventions](engine-coordinates.md). `Extract()` makes
a full, owned copy of mesh instances in ascending scene ID order. Transform-only
parents still affect their descendants. Each instance contains its stable
ID, mesh asset ID, and previous and current world poses. At tick zero both
poses are identical. A snapshot remains valid after edits and world destruction.

## Verify

The [hosted replay](../../Examples/Engine.Replay/README.md) compares every
extracted pose for 600 ticks on the same build. This check covers observable
scene state. It makes no guarantee of bitwise agreement across compilers or
architectures.

```bash
cmake -S Packages/NGIN.World -B build/world -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/world
ctest --test-dir build/world --output-on-failure --no-tests=error
```

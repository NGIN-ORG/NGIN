# Engine.Replay

Run the [grove](../Engine.Scene/content/grove.scene.json) in two independent
[NGIN.World](../../docs/guides/ngin-world.md) simulations. The executable
loads a staged scene and a recorded movement route. It needs no window,
renderer, asset cooker or graphics SDK.

From the repository root, use a current workspace CLI.

```bash
ngin validate --project Examples/Engine.Replay/Engine.Replay.nginproj
ngin run --project Examples/Engine.Replay/Engine.Replay.nginproj --configuration Release --output build/manual/Engine.Replay
ngin test replay --project Examples/Engine.Replay/Engine.Replay.nginproj --configuration Release --output build/manual/Engine.Replay
```

The [Core run loop](src/main.cpp) calls the host once per tick, then applies
the same input to both worlds. One advances by 1/60 second, the other takes
a single step. Each tick compares the object IDs, mesh IDs and both world
transforms for every instance. The run fails on any mismatch or if the grove
never moves. With the supplied files the application prints

```text
Matched 600 ticks in two worlds with 3 mesh instances each
```

Each line of [route.txt](content/route.txt) contains a zero-based tick and
the X and Z movement axes. Ticks must increase strictly and stay in 0–599. Each
axis is `-1`, `0` or `1`. Changes apply before the named tick and persist
until the next line. The sample moves object 1 at three metres per second
on each active axis, carrying all three trees with it.

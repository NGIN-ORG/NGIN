# Mosslight

Gather ten ember moths and carry them to the shrine across Twilight Glen. A short jump
gets past the thorns. Hold jump to clear four tiles or take a high branch. The blue
lanterns mark checkpoints. Collected moths survive a fall.

![The fox and two glowing moths at the first ravine](docs/mosslight.png)

## Play

From the repository root, with the [native prerequisites](../../docs/contributing/building-ngin.md)
and `ngin` on PATH, run the product with the output directory below. Its Stage section
consumes the pack produced by the cook action there.

```sh
ngin run --project Examples/Engine.Woodland/Engine.Woodland.nginproj --configuration Release --output build/players/Engine.Woodland -- --vulkan
```

Use `--d3d12` on Windows for Direct3D. `--allow-software` opts into a software adapter.
For a portable local copy of the running layout, copy the entire
`build/players/Engine.Woodland/stage` directory. Launch `bin/Engine.Woodland` from
the copied directory, using the `.exe` suffix on Windows. The staged game reads
`content.ngap`, `glen.scene.json` and optionally `trail.run` beside `bin`.
Use `ngin publish` with the same project, configuration and output arguments
to create `dist/Engine.Woodland-0.1.0-demo.zip`. Extract the archive in full.
The packaged game locates its default map and pack relative to its executable.
Explicit map, replay, save and capture paths follow the working directory.

| Action | Keyboard / mouse | Xbox layout |
| --- | --- | --- |
| Move | A D or arrows | Left stick or D-pad |
| Jump | Space, W or Up | A |
| Restart / pause | R / P | Y / Start |
| Zoom | F or mouse wheel | Press right stick |
| Play / edit | Tab | Back |
| Move brush | Mouse, WASD or arrows | Left stick or D-pad |
| Cycle brush | Q / E | LB / RB |
| Paint / erase | Left / right mouse or Space / Delete | A / B |
| Undo / redo | Z / Y | Left / right trigger |
| Save / reopen saved map | F5 / F9 | X saves |

F3 cycles through FPS and milliseconds, the frame-time graph and no counter.
H toggles the HUD, M toggles effects and Escape quits. Windows uses XInput
and WinMM for short synthesized effects. Linux supports Xbox-style joydev
controllers at `/dev/input/js0` and runs silently. The game has no music.
Automated replay and bounded window runs also suppress playback.

## Open in the scene editor

On Windows, run from the repository root with the usual native build
environment. Add `-NoBuild` on later launches to skip staging.

```powershell
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Woodland -Api d3d12
```

The [editable scene](content/glen.scene.json) has one object per occupied
cell. Press **G** for grid lines and **F8** to switch between the lit
scene and the cooked tile icons. Pan with right drag and zoom at the cursor
with the wheel. Pick the fox and move it in XY to set a new spawn. The fox
and shrine are hand-placed objects so a brush stroke cannot erase them.
In **Assets**, choose a tile mesh and use **Tiles** to paint. The same
operations are available as `scene.tiles.paint` and `scene.tiles.erase`.

| Mesh | Tile | Mesh | Tile |
|---|---|---|---|
| 7501 | Rock | 7506 | Moving ferry |
| 7502 | One-way branch | 7507 | Ember |
| 7503 | Ramp up | 7508 | Lantern |
| 7504 | Ramp down | 7509 | Fox spawn |
| 7505 | Thorns | 7510 | Shrine |

Coordinates use the bottom center of a cell, X from 0 to 111 and Y from
0 to 17, increasing upwards. The game rounds translated positions to the
nearest cell. Play checks for valid tile meshes, no rotation or scale,
zero Z, no overlapping cells, one spawn with headroom, one shrine and at
most 64 embers. Sprites 7401 through 7410 are animation frames. Use the
tile meshes for gameplay. Color and opacity edits to the cooked icons
affect the editing proxy only.

Press **F5** for project play in the lit view. The editor runs two game
ticks per simulation tick. **A/D** move, **Space** jumps, **R** restarts,
**F7** pauses, **F6** steps and **Escape** restores the editing camera and
document. The embedded game uses keyboard input and runs silently. Save
with **Ctrl+S** and point the standalone player at the saved document with
`--scene <path>`. The fully staged player uses its own copy by default.
Run the launcher with `-Verify -Validation` for the offscreen integration
check, including project play, pause, step, camera changes and cancellation.

## In-game workshop

Run with `--edit` or press Tab while playing. Use the arrow keys to pan to a
distant tile. Drag to paint across chunk edges. A stroke takes one of 32 undo
slots. Moving the fox or shrine relocates the existing marker. Press Tab to
test from the new spawn. Changes stay in memory until you save.

`--level <path>` loads a text map such as the original [glen.map](content/glen.map)
in place of the scene document. `--save-level <path>` chooses where
F5 writes and F9 reads, defaulting to `workshop.map` in the working directory.
Use a path outside the stage for work you want to keep across clean builds.
Saving validates the grid and spawn, then replaces the destination atomically.
Reopening a saved map resets the undo history. Reachability is up to the designer.

The text format starts with `MOSSLIGHT 1` followed by 18 rows of 112 cells,
with the origin at top left. Each cell measures 16 pixels. `#` is stone, `=` a
one-way branch, `/` and `\` are slopes, `^` marks thorns and `~` a moving ferry.
Use `*` for up to 64 moths, `C` for a checkpoint, `P` for the fox and `H` for
the shrine. A dot clears a cell. Include exactly one fox and one shrine and
leave room above the fox.

## Replay and inspect

In the staged directory try these invocations. The first runs all 1,139 ticks
without opening a window, creating a graphics device or loading the pack.

```sh
bin/Engine.Woodland --headless --replay trail.run
bin/Engine.Woodland --replay trail.run
bin/Engine.Woodland --replay trail.run --tick 156 --capture jump.ppm
bin/Engine.Woodland --verify --vulkan --validation
bin/Engine.Woodland --frames 12 --edit
```

`--tick` stops replay at a specified step for headless inspection or capture.
`--capture` writes an RGB PPM at 1024×576. The README image is the opening
Vulkan capture encoded as PNG. Use `--zoom` to start closer and `--no-hud` to
hide labels. With `--frames` a replay advances one tick per frame until its
input ends. An interactive replay uses real time. See [trail.run](content/trail.run)
for the run-length format. Each line contains a positive tick count, a space,
a direction (`L`, `R` or `.`) and the jump button (`J` or `.`).

The focused test harness builds from the repository root.

```sh
cmake -S Examples/Engine.Woodland -B build/wood -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_WOODLAND_WINDOW=ON -DNGIN_WOODLAND_VALIDATION=ON
cmake --build build/wood
ctest --test-dir build/wood --output-on-failure --no-tests=error
```

For CPU-only tests configure with `-DNGIN_WOODLAND_PLAYER=OFF` instead of
the two window and validation options. `-DNGIN_WOODLAND_SOFTWARE=ON`
allows software graphics devices in player tests. The CPU suite compares
every tick after restart, verifies the ten pickups, seven jumps, zero falls
and win, and checks collision, level validation, save, reopen, undo and redo.

## Inside the frame

[Game.cpp](src/Game.cpp) advances the ECS runner and ember entities at 120 Hz.
The runner accumulates velocity in 1/256-pixel units. One-pixel sweeps, a
short jump buffer and ledge grace keep motion responsive. [Paint.cpp](src/Paint.cpp)
paints the original woodland into seven fixed planes at startup. Changing a
16-column strip repaints that strip and its border, rebuilds terrain normals and
uploads the whole sheet. Playing with an unchanged map reuses the upload.

The [Canvas renderer](../../Packages/NGIN.Renderer.Canvas/README.md)
combines parallax terrain, a painter-ordered
`NGIN.Renderer.2D` pass, four local lights with eight mask samples per
shadow ray, foreground plants, particles and a pixel-font HUD. It uses no
3D renderer. Camera origins snap once for the draw and mouse pick. The
`--verify` checks exercise fractional camera positions, a tile seam, atlas
retirement and replacement, and an ember / fox / ember overlap. Reordering
the two ember draws into one batch changes a sampled cheek pixel.

To reuse the art, cook [fox.asset.json](content/fox.asset.json) and one or
more `sprite-N.asset.json` files from [content](content/). The texture is
7400. Mesh IDs 7401–7402 idle, 7403–7406 run, 7407–7408 rise and fall, and
7409–7410 flap translucent wings. Each mesh stores the trimmed frame,
page UVs and pivot in its vertices. Render at scale 16 in pixel units.
[DrawSprites.cpp](tools/DrawSprites.cpp) is the original source for the atlas,
one-pixel gutter extrusion and quads. Build the `DrawSprites` target and run
it with an existing scratch directory to regenerate the eleven inputs.

Background reading includes [pixel sweeps](https://www.mattmakesgames.com/articles/celeste_and_towerfall_physics/index.html),
[2D lighting](https://docs.godotengine.org/en/stable/tutorials/2d/2d_lights_and_shadows.html),
[XInput](https://learn.microsoft.com/en-us/windows/win32/xinput/getting-started-with-xinput),
[WinMM playback](https://learn.microsoft.com/en-us/previous-versions/dd743680(v=vs.85))
and the [Linux joystick interface](https://docs.kernel.org/input/joydev/joystick-api.html).

## Sprite stress test

Run `bin/Engine.Woodland --vulkan --benchmark 40` or replace `--vulkan`
with `--d3d12`. This needs GPU timestamp support. The test moves 100,000
half-scale moths over a 1024² target and sorts by unique painter rank.
Two long runs and alternating 256-sprite runs use the same positions and
sprite frames. One warmup precedes 40 measured frames per workload.

| API / run size | Draws | Transform bytes | CPU sort, ms | GPU sprite pass, ms | Clipped, ms | Difference, ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| Vulkan / 50,000 | 2 | 6,400,128 | 7.626 | 0.095 | 0.079 | 0.016 |
| Vulkan / 256 | 391 | 6,425,024 | 6.045 | 0.068 | 0.059 | 0.009 |
| D3D12 / 50,000 | 2 | 6,400,128 | 5.662 | 0.089 | 0.057 | 0.032 |
| D3D12 / 256 | 391 | 6,425,024 | 6.519 | 0.071 | 0.063 | 0.008 |

These are sample means from Windows x64, clang-cl Release and an RTX 4080.
The clipped control shifts all sprites offscreen. The difference estimates
rasterization, sampling and blending together. Timing noise matters at this
scale. The pass interval excludes transform copies, CPU command recording,
graph setup and presentation. The renderer reports draws and upload bytes
for one 64-byte camera per draw plus 64 bytes per instance.

On the same machine `--verify` replaced the atlas eight times, transferring
430,080 unpadded texel bytes. Rebuilding the sprite pipeline, uploading the
page and meshes, drawing, waiting and comparing a 512×288 readback averaged
2.24 ms on Vulkan and 2.58 ms on D3D12 with validation off. Each reload
produced the exact starting frame. This tests explicit replacement and
retirement of a single page. There is no streaming cache or eviction policy.

Both backends changed 18,704 opening pixels with the lamps enabled. Disabling
only occlusion changed 5,772 pixels. Replacing terrain normals with a flat
normal changed 1,583. The test checks that disabling the lamps never
brightens a channel and disabling shadows never darkens one.

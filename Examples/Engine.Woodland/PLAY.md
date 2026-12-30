# Mosslight · Twilight Glen

Extract the entire archive and open `bin/Engine.Woodland.exe`. Catch ten ember
moths on the way to the shrine. Blue lanterns mark checkpoints. You keep your
moths after a fall.

Move with A and D or the arrow keys. Tap Space to hop or hold it for a longer
jump. R restarts, P pauses, F changes zoom and Escape quits. Press Tab to edit,
Q or E to change brush, left or right click to paint or erase, Z or Y to undo
or redo, and F5 to save your map. Keep a copy of the original for replays.
F3 cycles through FPS and milliseconds, the frame-time graph and no counter.

From the extracted directory run `bin/Engine.Woodland.exe --replay trail.run`
to watch the included route. Add `--headless` to verify it without a window.
Use `--d3d12` to switch from Vulkan to Direct3D 12 on Windows.
The default authored document is `glen.scene.json`. Use `--scene <path>` for
another editor document or `--level <path>` for a workshop map.

The NGIN contributors authored the atlas, map, replay, sound effects and
procedural woodland. See Examples/Engine.Woodland in the NGIN repository,
including tools/DrawSprites.cpp, and the included Apache 2.0 license.

# Pier 07

A short walk from a wet quay to a boat repair shop and back. This is the
second [M7 lighting scene](../../docs/plans/ngin-engine-forest.md#m7-lighting-and-weather).
It revisits the fishing village, boats and lighthouse of
[Porto Lume](../Graphics.Harbor/README.md) with procedural geometry and the
optional [Waterfront renderer](../../Packages/NGIN.Renderer.Waterfront/README.md).
The original harbor stays available for regression tests.

Try [the shared display controls](../../docs/guides/ngin-post-processing.md)
with `--shot bench --tone aces2 --auto-exposure on --ev .6 --bloom .05`.
An explicit `--auto-exposure` choice replaces the positional exposure of
the original walk. The default walk is unchanged.

## Open in the editor

```powershell
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Quay -Api d3d12
```

In the hierarchy, move a loading stack or rotate one of the boats. The preview
rebuilds the affected layout on commit. F5 starts the same walk as the player
from the authored camera. Hold W and press E near the door to go inside.
F7 pauses, F6 advances a tick, Esc or F5 stops. Save the scene to keep edits.
Pass `--scene Examples/Engine.Quay/content/quay.scene.json` to an existing
staged player to use the current document without restaging.

The [document](content/quay.scene.json) controls ten named prop groups via
their stable object IDs. Mesh 101 marks each group's pivot. Transforms, RGB
tints and deletion affect the procedural mesh. The bench, drums, spare parts
and loading stacks have matching horizontal collision bounds in play. The
three fixture IDs control position, linear intensity, color, radius, range
and switch state. Only the pendant accepts a shadow switch. The renderer
uses fixed fixture shapes. Extra IDs and arbitrary mesh substitution have no
placement rule. The harbor shell, portal and distant lights remain procedural.

After staging the editor, player and preview, run
`python -I Examples/Engine.Quay/TestEditor.py d3d12` or replace `d3d12`
with `vulkan`. This checks the blocked and open paths in the running editor
and compares player captures after a saved stack edit and lamp switch.

## Walk the quay

From the repository root in a Windows developer shell with the built CLI,
clang-cl, Ninja and shader tools available, run

```powershell
$env:CC = 'clang-cl'
$env:CXX = 'clang-cl'
$env:CMAKE_GENERATOR = 'Ninja'
.\build\dev\Tools\NGIN.CLI\ngin.exe stage --project Examples/Engine.Quay/Engine.Quay.nginproj --configuration Release --output build/players/Engine.Quay
$game = '.\build\players\Engine.Quay\stage\bin\Engine.Quay.exe'
& $game --d3d12
```

Walk straight toward the sliding door and press **E** when you reach it.
Watch the light move over the desk, then turn around and look through the
wet windows. Walk back outside, close the door with **E** and look across
the water. **WASD** moves, the arrow keys or a right mouse drag turn the
camera, **R** restarts the walk and **Esc** exits. Use `--vulkan` to change API.
**F3** cycles through FPS and milliseconds, the frame-time graph and no counter.

The walk uses a small set of collision bounds around the quay, threshold,
panel, crates and bench. The door opens in 48 ticks and reverses if you
step back into a closing doorway. Only the workshop and the strip of quay
in front of it are walkable.

## Reproduce the shots

```powershell
& $game --headless
& $game --d3d12 --validation --replay
& $game --vulkan --validation --replay
& $game --d3d12 --validation --verify --shot pier --width 1440 --height 810 --capture build/pier.ppm
& $game --vulkan --validation --verify --shot water --width 1440 --height 810 --capture build/water.ppm
& $game --replay --frames 200 --capture build/inside.ppm
& $game --shot bench --time 1 --bounce 0 --capture build/direct.ppm
& $game --shot door --wetness 0 --capture build/dry.ppm
```

The `door` project test runs `--headless` before any window or GPU device is
created. It checks the closed stop, interaction at the stop, safe reversal,
entry and return, door closure and exposure recovery. The 60 Hz simulation
records 570 poses. The replay starts opening on tick 76, sees the bench
on tick 200, turns around, starts closing on tick 421 and ends on the quay.
The live player and replay use the same movement and interaction code.

| Option | Effect |
| --- | --- |
| `--shot` | Choose `pier` (open shop), `door` (closed), `bench`, `threshold`, `lane` or `water`. Keeps the camera fixed while lights, boats and water move. |
| `--replay` | Play the route. Add `--frames N` to stop at tick N, from 1 through 570. |
| `--capture path.ppm` | Render one pose offscreen to binary RGB. Defaults to `pier` or the last requested replay tick. |
| `--time seconds` | Offset animation time. A fixed shot capture starts at zero seconds. |
| `--wetness 0..1` | Vary the wetness of the paving independently of the sea. |
| `--bounce 0..1` | Scale the authored indirect terms. Basic sky and ambient light remain. |
| `--exposure 0.01..12` | Override the walk's adaptation or a fixed shot's chosen exposure. |
| `--reflection-divisor 1..4` | Divide each dimension of both planar targets by this number. The default is 2. |
| `--verify` | Render the requested pose twice and require identical readback on the selected device. Then check five pairs of control images. |

The five pairs change the door position, wetness, pendant time, indirect
term and harbor time respectively. Each pair must differ in at least one
pixel per thousand, with summed absolute RGB difference above 12 in 8-bit
units. These are smoke checks. Review the shots for leaks at the shut door,
glare around the glass and shimmer in the rigging and reflections. A passing
pixel count alone cannot establish lighting accuracy.

## Measure the route

```powershell
foreach ($api in 'd3d12','vulkan') {
    foreach ($divisor in 2,1) {
        & $game "--$api" --reflection-divisor $divisor --width 2560 --height 1440 --benchmark 240
    }
}
```

This presents eight warm-up frames at the first pose and evenly samples
the entire walk for the requested number of unpaced presents. The reported
percentiles are CPU wall-clock intervals between returns from Present.
They include queue pressure and presentation overhead. Startup and final
queue drain are excluded. Use a GPU profiler for individual pass costs.
Keep validation, capture and other GPU workloads out of a timing run.

## How the light works

* [Scene.cpp](src/Scene.cpp) builds an indexed mesh in memory from seed 1907.
  Wood, oxidized metal, glass streaks, paving joints, shallow puddles,
  waves and the evening sky use procedural shading. All content is local.
* [Renderer.cpp](../../Packages/NGIN.Renderer.Waterfront/src/Renderer.cpp)
  renders a 1024² moving pendant shadow map
  and two HDR planar views, one at the paving and one 82 cm below it at
  the harbor surface. Both include the window glass. Reflections survive
  when a lamp or boat leaves the main view. The water and puddle shaders
  distort the lookups with different slopes and fill missing sky analytically.
* The main view uses reverse depth, linear RGBA16F color and blended wet
  glass. A quarter-resolution separable bloom filter spreads the hot highlights.
  A depth-based contact term and film curve finish the display image.
* [Lamp.hlsli](../../Packages/NGIN.Renderer.Waterfront/shaders/Lamp.hlsli)
  approximates diffuse bounce around the
  desk and rear wall, sky fill and warm spill. A segment test through the door
  and window apertures controls direct transmission. Only the pendant has a
  shadow map. Other lights can leak around props. Glass reflects approximate
  sky and lamp radiance and does not refract the scene.
* Exposure follows position through the doorway. The target multiplier goes
  from 1 outdoors to 1.74 indoors with slower entry than recovery. This is a
  reproducible spatial approximation. View luminance does not drive it.

This raster baseline leaves traced GI, transparent refraction, temporal
filtering and high-sample reference comparisons for later experiments.
The repeated houses, fixed ridges and thin geometric details are visible
limits of the scene, especially in motion.

# Rowan Mere, Sponza, the woodland chapel and Alder Basin

Start with the [indoor lighting demos](#surface-cache-lighting) to open the
chapel doors or explore Sponza. Choose [Alder Basin](#alder-basin) for the M8.5 large-world flight or
[River Tarn](#river-tarn) for the M7 lighting flight. Launch without a
shot for the playable M6 course.

For M9, [edit Rowan Mere](../../docs/guides/ngin-editor-world.md) or
[cook and export it](../../docs/guides/ngin-world-cook.md). With the
Windows player staged, run this from the checkout for the live 80 s tour.

```powershell
.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe --d3d12 --world reach --scene Examples/Engine.Meadow/content/kit/mere.scene.json --gi surface --shot flight
```

Omit `--shot flight` to explore from the first camera key. **G** follows
the ground. The [journal](../../docs/journal/m9.md) includes native
editor screenshots, independent replay checks and the held-out ridge.

Try [AgX, ACES 2 or Neutral](../../docs/guides/ngin-post-processing.md)
with `--demo sponza --shot arcade --tone agx --auto-exposure on`.
F6 cycles views, F7 toggles adaptation, F8 holds it and F10 cycles
diagnostics. Use **Post FX** in the native Basin or Meadow editor.

Walk through a small, enclosed meadow to survey post 06. Lift the wooden
gate and jump over the fallen alder. Watch the window title for the next
action. The [M6 journal](../../docs/journal/m6.md) shows the route, the
authoring tools and the first pass at the same lighting.

## Seeds and dust at the crossing

Run from the checkout in a Windows x64 developer PowerShell with clang-cl.
The [effects staging script](../Engine.EffectsLab/Stage.ps1) cooks the shared
programs. Before the first direct `ngin stage` of the Meadow player or
preview, run the cook below to populate `build/m10/programs`. The editor
launcher handles this when building both targets.

```powershell
./Examples/Engine.EffectsLab/Stage.ps1 -CookOnly
$ngin = './build/dev/Tools/NGIN.CLI/ngin.exe'
& $ngin stage --project Examples/Engine.Meadow/Engine.Meadow.nginproj --configuration Release --output build/players/Engine.Meadow
$game = './build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe'
& $game --d3d12 --world sector --scene Examples/Engine.Meadow/content/kit/mere.scene.json --gi surface --effects build/m10/programs
```

Look for a dust strike half a second into the first shot. **Space** triggers
another on the ground ahead. **G** and WASD kick up dust while walking.
**R** resets the route. Two seed sources stay at the roadside and maple as
the camera crosses the zero tile boundary. For a matched still, append
`--time .92 --capture build/m10/rowan.ppm`. Omit `--effects` and its path
for the control. Open `-Scene Rowan` in the editor and press F5 to run
the effects. The headless replay does not run them.

The player advances cosmetic particles on the 60 Hz scene clock and draws
the combined stream into HDR before post-processing. It uses the current
wind, a local ground plane per source and the visible depth for occlusion.
It retains up to eight live impact sources plus the opening strike. These
effects do not cast shadows, affect GI or appear in GI inspection views.
Run `python -I Examples/Engine.Meadow/tests/WorldEffects.py d3d12` or
substitute `vulkan` to check a settled repeat, disabled comparison and
the moving return to the maple across a seed cycle.

## Edit the indoor scenes

From a staged Windows build, run
`./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Sponza -Api d3d12 -LightsPanel -NoBuild`.
Use `-Scene Chapel` for the other building. Omit `-NoBuild` on first launch.
The source documents [Sponza](content/sponza.scene.json) and
[chapel](content/chapel.scene.json) own placements, local lights, keyframes
and grading. Press F5 in the editor or run the staged player with
`--scene Examples/Engine.Meadow/content/sponza.scene.json` or
`--scene Examples/Engine.Meadow/content/chapel.scene.json`.
These start with clustered lights. The `--demo` commands below keep the
original comparison lighting, emitters and camera presets. Choose one entry
point.

Select **Red curtains** in the hierarchy or click the fabric in the
viewport. Move Z by −2 m, release the gizmo, then undo and redo. Save
the document and reopen it to check the placement. In Sponza, each of
the 25 named objects controls one material group in the cooked kit. The
curtains of a given colour move together. Each group rotates about its
original bounds centre. Duplicate a group for another copy with its own
pivot and transform. For individually placed doors, benches and the altar
see [Chapel authoring](Chapel.md).

The `sponzaGroups` flag makes the object list authoritative. Every
`sponzaGroup` key refers to a cooked material ID. Deleting all copies
removes that group's triangles. Committing a new placement rebuilds
world-space vertices for display, picking, shadows and GI. Moving the
camera or changing a lamp leaves this geometry intact. The three masked
groups (foliage, chains and vines) keep their raster cutouts and stay out
of opaque local shadow and GI ray geometry. With no solid surfaces left,
the room skips GI until an opaque group returns.

The [architecture placement checks](tests/ArchitectureTests.cpp) compare
both buildings against the default meshes, exercise save and reopen and
check hit IDs after duplication and mirroring. Run them using the
[Windows instructions](Chapel.md).

## Choose a lighting path

**P** switches between the surface cache and irradiance probes in a live
GI demo without repair. In Sponza or the chapel, **H** selects the
[hybrid experiment](../../docs/journal/m810-hybrid.md). **P** then returns to
the surface cache. Let the new history settle before comparing shadows.
**I** cycles debug views. **L** switches emitters
in the chapel and the Sponza emission gallery.

```powershell
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
& $game --demo sponza --shot atrium --indirect hybrid --probe-density 2
& $game --demo sponza --shot emission --indirect probes --local clustered --tone agx --aa quality
& $game --demo chapel --indirect surface --local clustered --aa spatial
& $game --world reach --shot trail --indirect probes --probe-rays 64
```

| View option | Effect |
| --- | --- |
| `--indirect surface`, `probes`, `off`, `hybrid` | Surface remains the default in the indoor demos. Hybrid mixes probes and patches on Sponza and chapel architecture only. Use `--gi` to select the signal. Repair and reference require surface mode. Patch diagnostics in hybrid mode show the patch input. |
| `--contact-detail off`, `gtao`, `filtered`, `visibility`, `ssilvb` | **N** cycles contact policies in Sponza's DDGI surface view. The last three require DDGI. Filtered GTAO and the 32-sector visibility mask run at half resolution per axis. SSILVB returns local sunlit diffuse colour through that mask. See [measurements](../../docs/journal/m8114.md). Choose a single policy, including when using the existing `--gtao` switch. |
| `--probe-room uniform`, `sealed`, `divider` | Use with `--demo sponza` without a shot. The divider accepts `--door 0..1`, **O** and `--switch-door` in a sequence. |
| `--gi-debug` | Hybrid views include `probe`, `patch`, `weight`, `strongest`, `rejection`, `backfaces`, `validity`, `age`, `clamp`, `mix`, `result` and `segments`. Compare the result against `shading-bias`, `ignore-validity` or `fixed-weight` to isolate receiver bias, support and patch confidence. |
| `--indirect ddgi` | **C** in Sponza or its diagnostic rooms. Fixed grid plus two scrolling grids. Use `--gi-debug levels`, `age`, `relocation`, `visibility` or `confidence`. |
| `--probe-levels 1..3`, `--probe-budget 1..30720` | DDGI defaults to three levels, 1,024 updates per live frame, 64 rays per active probe. Try 4,096 for faster relighting. A single still refreshes every probe once. |
| `--probe-refine on\|off` | Optional live DDGI sampling for dim regions (default off). After four updates, probes with a poorly sampled dim lobe can double their rays per update, up to 512. The scheduled probe count stays fixed. Relighting restarts the decision. |
| `--probe-scroll`, `--probe-relocate`, `--probe-classify`, `--probe-directional` | Each accepts `on` (default) or `off` with DDGI. Disabling directional visibility uses the six broad distance lobes. |
| `--indirect splitrc` | **V** in Sponza or its diagnostic rooms. Single-frame 3D Split Radiance Cascades. One diffuse bounce. Choose `--split-rays 1..64` per fine cell (default 8). `--split-merge off` traces the same directions without sharing. With merging enabled, `--split-contact on` tests extra 50 cm rays only in angular bins with both blocked and open paths. Requires the ordinary surface or indirect view without debug overlays. |
| `--gi-debug exact`, `near`, `mid`, `far`, `coverage`, `transmittance`, `cells`, `occupancy` | Split RC comparison, isolated interval contributions and diagnostics. The unsplit control lacks the interval hierarchy. Coverage shows missing cells in red and incomplete parents in amber before fallback. Occupancy shows fine/middle/far table fractions as RGB. |
| `--probe-density 1` or `2` | Default 1. In indoor probe or hybrid mode, 2 doubles each building grid dimension. Sponza uses 18 MiB instead of 2.25 MiB for the field. Try it with a fixed sun. |
| `--hybrid-detail 0..1` | Surface weight when estimates agree and both have support, default 0.8. The surface takes over on disagreement or invalid probes. At 0, buildings show the probe estimate while both passes still run. At 1, missing support can still draw on probes. |
| `--local traced`, `clustered`, `off` | Traced is the original four-source path. Clustered supports up to 512 direct point or spot lights sharing a bounded shadow atlas. Only four point lights enter the current indirect estimator. |
| `--probe-rays 16..512` | Directions per probe, default 64. `--bounces` controls path length. Light or geometry changes can refresh the entire volume. |
| `--shadow-size 512`, `1024`, `2048` | Local map request. Use `--shadow-budget 0..512` to cap shadow requests and `--shadow-policy coverage` or `resolution` to prioritise slots or map detail within the atlas. `--fixed-shadows` disables variable softness. The sun uses its own settings below. |
| `--traversal auto`, `hardware`, `compute` | Ray traversal, also accepted as `--tracer`. |
| `--aa off`, `spatial`, `quality`, `ssaa` | Native, shared edge filter, 150% and 200% internal resolution. Existing Meadow modes remain available. |
| `--leaf-transmission 0..1` | Fraction of indirect light sampled from the back of a tree crown. Surface cache, reference and irradiance probes share a default of 0.5. Zero uses the authored side only. One uses only the tinted reverse side. The setting preserves the ray budget and leaves direct sunlight, grass and bark alone. |

With indirect and traced local light both disabled the forward path uses
its sky fill without a ray scene. For a strict direct control use
`--indirect surface --gi direct`. Local landscape shadows use opaque
buildings, terrain and trunk proxies near the lights. Leaves, water and
emissive shells do not cast into the atlas. Outdoor probe spacing is 8 m.
Thin wall leakage and loss of fine bounce detail are possible.

## Sun shadows

Use the same camera and resolution for comparisons. In Sponza, try
`--at 2 0 1.52 -85 -38` for the paving, then `--shot arcade` in a separate run.
For foliage use `--world reach --shot trail`. For a moving occluder, press
**O** at the chapel door.

| Option | Effect |
| --- | --- |
| `--sun-map auto` | Select the two-map indoor split for Sponza and the detail pass outdoors. Quality 0 keeps the classic layout. |
| `--sun-map classic` | Original map footprints and slope bias. |
| `--sun-map split` | Sponza only. Two maps cover 16 and 84 metres. |
| `--sun-map detail` | Keep the original coverage and add a 16 m moving depth map, at most 2048² or 16 MiB. |
| `--sun-map soft` | Use detail coverage with a bounded blocker search on close opaque surfaces. Foliage keeps a fixed filter. |
| `--shadow-view visibility` | Unlit black to lit white before clouds, GI, history and display processing. Sky is black. |
| `--shadow-view levels` | White for detail, mid-grey for the primary map and dark grey for wide coverage or fallback. Gradients show overlap. |

`--shadow` still sets the map resolution. `--shadows` still controls updates
in the fixed valley. The editor preview shares the automatic layout.
Run `python -I Examples/Engine.Meadow/tests/Shadows.py d3d12` or substitute
`vulkan` after staging. The fine reference requires an extra 512 MiB of GPU memory.

### Image stability

- `--aa edge` keeps the standard spatial edge filter. Compare `--aa native`
  (no spatial filter) and `--aa morph` (an experimental staircase search).
  Use `--no-temporal` as well for a native live landscape control. Avoid
  `--supersample` when comparing native pixels.
- `--contact-trace` tests a 14 cm screen-space trace with `--gi surface`
  or `--gi direct`. It reduces diffuse sunlight on nearby receivers.
  World shadows remain active and handle offscreen blockers. The old
  final-image darkening has been removed.
- For live, unauthored Basin or chapel runs with temporal sampling,
  `--history-view weight` displays the fraction reused in white.
  `--history-view rejection` shows absent vectors or resets in red,
  out-of-frame samples in magenta, depth disagreement in blue,
  large radiance changes in amber, partial coverage in cyan and
  accepted history in green. The colours indicate the test that fired.
  Stationary silhouettes can retain partial coverage after a depth mismatch.
  `--legacy-history` disables the new weighting for comparisons,
  including the foliage coverage resolve. Subpixel leaf edges retain
  locally bounded colour when a gap reveals a different depth. Moving
  edges lose that extra history by 0.32 pixels per frame.
- These history views require a window, film or sequence. Single stills,
  quality 0, tile overlays and authored terrain use the spatial path.
  Surface GI keeps its own history.

## Run on Windows

Use PowerShell 7 from the repository root with the [native CLI and
Windows build prerequisites](../../docs/contributing/building-ngin.md).
The committed [tree kit](content/README.md) is ready to use. No authoring
software or download is required to generate trees during launch.

```powershell
$ngin = '.\build\dev\Tools\NGIN.CLI\ngin.exe'
$env:CC = 'clang-cl'
$env:CXX = 'clang-cl'
$env:CMAKE_GENERATOR = 'Ninja'
& $ngin stage --project Examples/Engine.Meadow/Engine.Meadow.nginproj --configuration Release --output build/players/Engine.Meadow
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
& $game --d3d12
```

Keep the output path shown above. The authored Stage rules name the pack
there. The whole `stage` directory travels together, including notices.
Choose `--vulkan` for the other backend. The default 1600 × 900 window
uses a 2048² directional shadow map. Try `--supersample` to render twice
the output width and height, then resolve four samples per pixel.

| Action | Standalone player | Native editor with Meadow.Preview |
| --- | --- | --- |
| Walk and look | WASD, arrows or right drag to look | WASD, arrows |
| Open gate and jump | E, then J or Space | E, then J |
| Restart | R | F5 twice while playing |
| Save and restore | F5, F9 | Stop play to return to the edit session |
| Pause and step | — | Space, F6 |
| Stop | Esc | F5 |

Player saves default to `alder.save` in the working directory. Supply
`--save path` for a different file. Save version 2 records the character's
motion, the lift in progress, clock and objective. Loading a v1 latch
flag starts the character at the entry with that gate state.

## Surface cache lighting

After [staging on Windows](#run-on-windows), start at the closed doors.
Press **O** and watch the stripe of sunlight on the floor. Turn around and
use **L** to switch the lanterns. Use **J/K** to rotate the sun. In Sponza,
look at the ceiling of the arcade beside the colored curtains. Choose
**emission** and press **L** to toggle four colored globes. Compare the
vault and the wall under the window. This shot lowers sunlight to 0.16
unless you supply `--intensity`. The emitters respond to `--emission`
independently of the chapel's `--lamps` control.

```powershell
& $game --d3d12 --demo chapel --shot door --door 0 --azimuth 10 --elevation 24 --cloud 0.1
& $game --d3d12 --demo chapel
& $game --d3d12 --demo chapel --shot exterior
& $game --d3d12 --demo sponza --shot arcade
& $game --d3d12 --demo sponza --shot emission
& $game --d3d12 --demo sponza --shot shadows
& $game --d3d12 --demo sponza --at -10 3.9 1.53 80 -2
& $game --d3d12 --world reach --shot trail --gi surface
```

WASD moves, right drag looks, Q/E changes height, Shift accelerates, R
returns to the camera and Esc exits. **I** cycles surface GI, indirect,
patches, direct and ambient. The two standalone demos start with surface GI.
The landscape keeps ambient lighting by default. In the native editor,
open Basin and search for GI in the command palette or use the
[view.gi commands](../../docs/guides/ngin-editor-automation.md).
These are transient viewport settings. The chapel and Sponza ship as
player demos.

| Option | Selection |
| --- | --- |
| `--demo sponza --shot` | `atrium` (default), `arcade`, `gallery`, `emission` or `shadows`. The last two include colored globes. Press **L** to toggle them. [Crytek Sponza by Frank Meinl, adapted for NGIN under CC BY 3.0](content/sponza-NOTICE.txt). |
| `--demo chapel --shot` | `sanctuary` (default), `door` or `exterior`. [Stone and timber sources](content/chapel-NOTICE.txt). |
| `--door` | Chapel opening fraction from 0 to 1. Set lamp and emissive strengths independently with `--lamps` and `--emission` from 0 to 10. |
| `--gi` | `ambient`, `surface`, `indirect`, `patches`, `direct` or the still-only `reference`. See [indoor diagnostics](#indoor-lighting-checks) for additional views. The false colors identify spatial patches. Black can indicate missing slots or the distance cutoff. |
| `--tracer` | `auto` prefers inline ray queries. Force `hardware` or `compute` for comparison. Start with `--rays 1 --bounces 1` on slower hardware. |
| `--patches` | A power of two from 16384 to 524288. Default 131072. |
| `--gi-profile` | `performance`, `balanced` (default), `high` or `ultra`. Independent of the landscape's `--profile`. |
| `--rays` | Fix the budget at 1–64 paths per winning patch, including warm-up. Stills otherwise use 32 on hardware and 8 on compute. |
| `--bounces` | 1–4 path segments, default 2. |
| `--bounce-cache` | `on` (default) or `off`. Reuse indirect light from secondary hits, including off-screen surfaces, in live multi-segment surface and indirect views. Disabling reuse keeps the same buffer allocation. |
| `--gather` | `stochastic` (default) rotates eight neighbor taps around each receiver. `grid` uses regular spacing as a control. |
| `--adaptive` | `on` (default) adjusts live hardware path counts using past variance. `off` fixes the count. Compute uses fixed counts. |
| `--history` | Maximum primary GI history from 1 to 96 updates. At 1, secondary reuse and adaptive ray counts are disabled. |
| `--filter` | `adaptive` (default) smooths noisy directional estimates and tests for occluders. `fixed` uses the original spatial kernels and single temporal average. |
| `--guiding` | `on` (default) favors directions near the normal and the brighter half of the hemisphere. `off` tests the original uniform estimator. |
| `--surface-filter` | Live Sponza / chapel Surface GI defaults to `stable`. `original` reproduces the previous baseline. `spatial` uses eight planar neighbours and revised patch smoothing. Stable also gives fresh masonry 32 paths twice then 16 six times on the balanced adaptive hardware path and averages mature patches for longer. Compute and explicit ray budgets retain their counts. **B** compares Original and Stable, clearing patch history. |
| `--surface-accumulation` | `live` (default) or `settle`. Settle adds a running average of indirect light on matching stationary masonry after eight unchanged updates. It keeps accepting samples at the history limit. Camera motion resumes ordinary reprojection. Try `--demo sponza --shot arcade --indirect surface --surface-accumulation settle`. Use a sequence for offscreen comparisons. See [measurements](../../docs/journal/gi-parity.md). |
| `--patch-detail` | `adaptive` (default) splits close architectural patches from 16 to 8 cm. `fixed` keeps 16 cm throughout the building. With `--surface-filter stable`, both sizes run briefly around each split and their estimates crossfade. Nearby, front-facing masonry interpolates compatible patch centers as they grow on screen. |
| `--local-sampling` | `auto` (default) traces alternate local-light samples on the half-resolution grid at 1080p and above for live budgets of four paths or fewer. `dense` keeps every grid sample, as do stills and higher ray budgets. |
| `--gi-resolution` | `half` or `quarter` along each axis for the lighting grid. Rasterization and composition stay at full resolution. Reference always traces each receiving pixel. |

| Live GI profile | Base paths | Segments | Primary slots | Grid |
| --- | ---: | ---: | ---: | --- |
| Performance | 2 | 1 | 65,536 | Quarter |
| Balanced | 4 | 2 | 131,072 | Half |
| High | 8 | 2 | 131,072 | Half |
| Ultra | 12 | 3 | 131,072 | Half |

Explicit `--rays`, `--bounces`, `--patches` and `--gi-resolution` take precedence in either
order. In Balanced, adaptive hardware tracing starts new architectural
patches with 16 paths for each of the first two updates. Other surfaces
start with eight. Press **I** to see the indirect contribution by itself. Light
reaching a receiver directly from a lamp or globe is now in the direct
view. See [the dim atrium experiment](../../docs/journal/m863b.md).

### Indoor lighting checks

Use the dark aisle to check for bright horizontal lines at the base of
the wall, then watch the stone ribs above the chapel window. The aisle
and atrium shots have no coloured globes. Compare the same camera path
in the [M8.8.2 journal](../../docs/journal/m882.md).

```powershell
& $game --demo sponza --at -10 3.9 1.53 80 -2 --gi surface --d3d12
& $game --demo sponza --at -10 3.9 1.53 80 -2 --gi missing --gi-repair on --d3d12
& $game --demo chapel --shot sanctuary --gi surface --tone interior --gtao on --vulkan
```

| Option | What to look for |
| --- | --- |
| `--gi missing` | Red marks unsupported receivers. Green means a wider search found suitable taps. Blue marks a targeted ray estimate when enabled. |
| `--gi rejection` | Fractions of the nine initial taps rejected by depth (red), geometry (green) or missing irradiance (blue). |
| `--gi confidence` | Brighter pixels have stronger spatial support. |
| `--gi bias` | Receiver offset from blue to red over 0–3 mm. |
| `--gi-repair on` | Optional live hardware tracing in half-resolution surface, indirect or missing views. A previous miss schedules up to four paths at one current pixel per 2 × 2 block. No work on the first frame. |
| `--gtao on` | Optional short-range occlusion on architectural indirect light in the surface view. |
| `--tone interior` | Lift the darkest tones with a hue-preserving luminance curve. Default `classic`. |
| `--ev` | Fixed exposure compensation from −4 to +4 stops, default 0. Adds to the base exposure in stops, so `--exposure 2 --ev -1` equals `--exposure 1`. |

Use the debug views without overlays or verification. Display grading and
AA bypass these masks. The two optional lighting switches default to
`off`. The normal adaptive filter reprojects only indirect light on
architecture. `--filter fixed` and `--history 1` disable that reprojection.
Use `--aa native` to inspect edges without the spatial display filter.

Use the same camera and resolution for the three controls. Reference mode
traces 128 samples per receiving pixel and requires hardware queries, no
supersampling or overlay, and at most 960 × 540 pixels. It shares the
scene approximation with the cache. See the [journal](../../docs/journal/m86.md)
for comparisons and the limits of these measurements.

```powershell
foreach ($mode in 'ambient','surface','reference') {
    & $game --d3d12 --demo sponza --shot arcade --width 960 --height 540 --gi $mode --capture "arcade-$mode.ppm"
}
& $game --vulkan --demo chapel --shot door --door 0 --width 960 --height 540 --verify --validation
python -I Examples/Engine.Meadow/tests/Lighting.py d3d12
python -I Examples/Engine.Meadow/tests/Lighting.py vulkan
foreach ($api in "d3d12", "vulkan") {
    python -I Examples/Engine.Meadow/tests/Interiors.py $api --atrium --debug
    python -I Examples/Engine.Meadow/tests/InteriorFinish.py $api
}
```

### Measuring stability

Use `--sequence 64` to capture successive live frames with the scene clock
held fixed. This preserves sampling variation, jitter and history.
Use `--advance 0.4` to animate 0.4 seconds of wind over the sequence.
`--sequence-path reverse` turns the motion back at the midpoint and
`--sequence-path cut` applies it all at once there. The default is linear.
`--switch-door` toggles both chapel doors at the midpoint.
Use `--slide` for lateral travel and `--rise` for vertical travel, each
from −10 to 10 metres. A negative rise moves the camera down. Both
offsets follow the same sequence path and can be combined.
Use `--turn` for camera yaw and `--sun-sweep` for sun azimuth. Both
take a total change from −360 to 360 degrees. `--switch-emission` toggles
the Sponza globes in `emission` or `shadows`, or the chapel's lanterns halfway through.
Output is a stream of 2–600 concatenated P6 images. A 64-frame
640 × 360 capture occupies about 42 MiB. Use with a world or demo,
separately from `--film`, `--verify`, `--cold` and the still-only reference.

```powershell
& $game --d3d12 --demo sponza --shot arcade --width 640 --height 360 --sequence 64 --capture build/arcade.ppm
& $game --d3d12 --demo sponza --at -10 3.9 1.53 80 -2 --width 640 --height 360 --sequence 64 --slide 0.6 --capture build/aisle.ppm
& $game --d3d12 --demo sponza --shot emission --width 640 --height 360 --sequence 64 --switch-emission --capture build/lights.ppm
& $game --d3d12 --world reach --shot trail --gi surface --width 640 --height 360 --sequence 64 --turn 12 --capture build/canopy.ppm
& $game --d3d12 --world reach --at -72 87 2.75 -24 6 --gi indirect --indirect surface --width 1024 --height 640 --sequence 81 --rise 4.4 --sequence-path reverse --capture build/crown.ppm
```

To check the close branches, stage the player and run the [foliage test](tests/Foliage.py)
from the repository root with Python and NumPy. It tracks one spray during
vertical motion in both indirect modes and checks a leaf under three sun angles.
Use `vulkan` in place of `d3d12` to repeat on the other API.

```powershell
python -I Examples/Engine.Meadow/tests/Foliage.py d3d12 --traversal hardware
python -I Examples/Engine.Meadow/tests/Foliage.py d3d12 --traversal compute
```

See the [crown and shadow comparisons](../../docs/journal/m8115.md),
the [original stability tests](../../docs/journal/m86-stability.md)
and [first-frame and motion comparisons](../../docs/journal/m86-refinements.md).

## Frame times and issue reports

**F3** cycles between a rolling FPS and millisecond label, a graph with
pass timings and a hidden overlay. Use `--stats compact`, `--stats graph`
or `--stats off` to start in a particular mode. Only successful Present
intervals count. The label updates four times a second and resets on
resize. Benchmarks start with the overlay off. Reference captures and
replay checks exclude it. CPU submission can include waits. GPU work sums
the measured lists and can trail the current image. `--no-gpu-timings`
keeps the CPU and Present information visible without timestamps.

Press **F4** in the interactive player or native editor to save
`ngin-issue-*.json` in the working directory. To choose another existing
directory, set `NGIN_REPORT_DIR` before launch. Set `NGIN_REPORT_ON_EXIT=1`
for automatic export at process exit. Reports include up to 120 recent
frame intervals, hitch flags over 33.33 ms, camera, size, adapter, driver,
build and scene file fingerprints, initial settings and grouped diagnostic
events. The editor records the scene file at open. Save a separate copy of
your edits to reproduce an unsaved change. The file fingerprints are
64-bit FNV-1a identifiers. The procedural Basin run identifies the staged
Basin document. A custom `--scene` uses that file instead.

The recorder keeps 256 event groups. Repeats among the last 16 groups
within two seconds update their counts. File output records the first
occurrence and each doubling. The JSON report keeps the full counts.
Set `NGIN_LOG_DIR` to an existing directory to enable the optional
NGIN.Log rotating file sink with a 1 MiB rotation threshold and
`maxFiles=3`. Use `--validation` for graphics validation messages. Paths
and likely credential-bearing messages are redacted. Inspect the file
before sharing it. Nothing is uploaded automatically.

To record frame and queue samples, run the following from the repository
root with the staged player. The second CSV adds `.gpu.csv` to the trace
filename. Each row identifies the frame, warm-up flag, queue, submission
and pass. A missing timestamp is written as `missing`.

```powershell
& $game --world reach --shot flight --gi surface --d3d12 --width 2560 --height 1440 --gpu-timings --benchmark 10000 --trace build/flight.csv
python -I Examples/Engine.Meadow/tests/Timings.py --audit build/flight.csv
python -I Examples/Engine.Meadow/tests/Timings.py d3d12
```

## Alder Basin

After [staging on Windows](#run-on-windows), start here. See the
[illustrated journal](../../docs/journal/m85.md) for matched cameras and a recorded tour.

```powershell
& $game --d3d12 --world reach --shot flight --width 2560 --height 1440
& $game --d3d12 --world reach --shot trail --profile ultra
& $game --d3d12 --world reach --at 0 15 .72 38 -18
& $game --vulkan --world reach --shot alpine --mesh
& $game --d3d12 --world reach --shot bank --quality 2
& $game --d3d12 --world reach --shot flight --progress .155 --time 14 --elevation 13 --azimuth 104 --wetness .26 --exposure 1.33 --quality 2
```

The flight takes 90 seconds from the overlook to a shaded woodland
path. It reverses at the ends. Take over with **WASD**, **right drag**
or the **arrow keys**. **Q/E** descend and climb. Hold **Shift** to
travel fast, press **G** to follow the ground and **R** to return to the
start. Use **Esc** to exit. The Basin is a free camera landscape. For the
gameplay course and headless simulation use Alder Reach.

| World | Playable rectangle | Population |
| --- | --- | --- |
| `sector` | 1,024 × 1,024 m | 36,545 logical trees, shorter flight within the same central terrain |
| `reach` | 3,072 × 5,120 m | 474,244 logical trees with habitat masks, clearings, a river and trail |
| `stress` | 3,072 × 5,120 m | 10,000,000 synthetic stems, including wet and steep ground |

The coarse horizon ring contributes no playable area. The population
is derived from fixed world coordinates. Near cells generate tree meshes.
Farther cells group crowns. The number of logical stems differs from
the number of individual trees submitted to the GPU.

### Quality profiles

| `--profile` | Page MiB | Scan MiB | Grass density | Detail | Shadow side |
| --- | ---: | ---: | ---: | ---: | ---: |
| `scalable` | 448 | 48 | 0.55 | 0.8 | 1536 |
| `high` (default) | 768 | 164 | 1 | 1 | 2048 |
| `ultra` | 1536 | 164 | 1.5 | 1.4 | 4096 |

The Basin player and preview load the same [scanned materials](content/README.md#alder-basin-surfaces)
from the staged folder. A BC5/BC7 capable GPU is required. The preview
uses the default Basin settings and its own viewport shadow configuration.
The player accepts independent overrides before or after a profile.

- Use `--textures 8` through `--textures 1024` to cap the uploaded scan mip
  payload in MiB. The highest available resolution is 4K. A smaller cap
  drops the largest top levels first. The cap excludes driver allocation
  padding, upload scratch and the small generated crown and grass masks.
- Use `--grass 0` to isolate the terrain. Values up to 2 scale the number
  of roots per patch. They leave the field distances and large plants alone.
  At High, curved blades reach 22 m, medium tufts 70 m and broad patches
  165 m where terrain samples are available. The ground material persists.
  Very small page budgets can force coarser terrain without blade placement.
- Change `--shadow`, `--budget` or `--detail` separately. The existing
  `--quality` switch controls the lighting path and remains independent.
  A benchmark CSV includes `surface_bytes` and `grass_triangles`. The latter
  counts submitted templates in the main view before shader rejection.

### Views and diagnostics

- Choose `--shot lookout` (default), `bank`, `trail`, `alpine` or `flight`.
  Use `--at X Z HEIGHT YAW PITCH` instead of a shot for any other location.
  Height is metres above the ground or water. Angles are degrees, zero
  looks down −Z. Try `--at -986 1774 64 149 -16` in the large world.
- Add `--tiles 1` for level colours, `2` for active blends, `3` for
  projected error or `4` for normals. Compare `--crowns cluster`
  (default), `impostor` and `voxel` at a fixed camera.
- Indexed draws are the default. `--mesh` requests native mesh shading
  for the main view on capable devices. A zero mesh group count means
  indexed draws. `--no-cull` disables the CPU page visibility check.
- `--budget` sets the resident geometry and placement grid cap in MiB (64–3072, default
  768). The cap excludes pending CPU jobs, GPU retirement, material
  textures and render targets. `--detail` scales projected error (0.5–1.7)
  within that budget. Small budgets drop the finest levels. `--cold`
  allows the first covered frame to display before detail finishes loading.
- The near and wide shadow maps both follow the camera. Leave the M7
  shadow mode switch unset. `--quality 0` disables reflection and temporal
  reconstruction. `--no-temporal` isolates the latter. A normal still
  capture waits for pages and uses a single unjittered sample. Use
  `--film 24 --capture basin.ppm` with `--shot flight` to see live
  streaming and history. At 1280 × 720 the raw P6 sequence needs 6 GB.

### Tree lighting

Use `--world reach --at -72 88 10 75 -9 --gi surface` to inspect the bark
inside the nearest crowns. Compare with `--gi direct` or `--gi reference`
at 960 × 540. The per-pixel reference shares the same geometry and
foliage model. It only removes cache sharing, filtering and history.

The GI scene keeps solid trunks. One-metre columns accumulate the optical
depth of overlapping crowns. Sky and light visibility sample the first
16 m of foliage along the ray. The 128 × 128 field uses 256 KiB per
landscape ray region. It merges vertical gaps between overlapping trees.
The raster sun maps still use the actual leaf cutouts. A quarter of the
primary leaf samples, on average, gather light through the back of the
leaf within the existing path budget. A fraction of the broad daylight
fill persists through the 24–40 m GI blend.

For a stationary comparison use `--world reach --at -33 96 7 0 -21
--gi surface --wind 0 --cloud 0 --fog 0`. Add `--leaf-aa` to sample
the alpha mask at four additional positions near ambiguous leaf edges.
The option applies to camera cutouts including distant crown cards.
It keeps the normal shadow pass and render resolution. It is off by
default. Compare moving and held views separately.

### Edit the basin

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Basin -Api d3d12
& $game --d3d12 --world reach --scene Examples/Engine.Meadow/content/kit/basin.scene.json
```

Rebuild the editor and preview modules together after the private ABI
change. The [editor guide](../../docs/guides/ngin-editor-workspace.md#explore-alder-basin)
covers jumping to saved cameras, pinning and swapping a second view.
The [command guide](../../docs/guides/ngin-editor-automation.md) covers
automation. The player command loads terrain strokes, planted trees and
authored props alongside procedural tiles and uses the player's own camera
route. Keep `"meadowBasin": true` at the root of a renamed Basin copy for
the editor. The player uses `--world reach --scene <file>`. The synthetic
stress population rejects landscape overrides. Both this view and the
editor preview omit temporal filtering. The older tree kit still supplies
the distant crown mask. Terrain, vegetation meshes and grass placement
are generated locally.

### Repeat the checks

The CPU checks use the same clang-cl developer shell and the staged
project's Release libraries. They also write a population survey to
`build/basin-checks/atlas.ppm`. Pass `-Film path/to/basin.ppm` to scan
the raw 1280 × 720, 24 fps flight before encoding.

```powershell
.\Examples\Engine.Meadow\tests\Check-Basin.ps1
python -I Examples/Engine.Meadow/tests/Streaming.py d3d12
python -I Examples/Engine.Meadow/tests/Streaming.py vulkan
python -I Examples/Engine.Meadow/tests/Grass.py d3d12
python -I Examples/Engine.Meadow/tests/Grass.py vulkan
python -I Tools/NGIN.Editor/tests/Basin.py d3d12
python -I Examples/Engine.Meadow/tests/Traversal.py build/my-basin-run --case reverse --case cuts
python -I Examples/Engine.Meadow/tests/Traversal.py build/my-quality-run --case scalable --case high --case ultra --case bare
```

The image comparisons require mesh-shader support and validation layers.
The editor test uses a scratch copy. Choose a new directory for the timing
script. Omit `--case` for the whole matrix. Use `--audit` to read existing
CSVs. A single flight can also write a trace directly.

```powershell
& $game --world reach --shot flight --benchmark 10000 --width 2560 --height 1440 --trace basin.csv
```

`--reverse` changes the starting end, `--laps 2` adds a return traversal
within the specified frame count and `--drops` jumps between distant poses.
They require a flight benchmark. `--benchmark` fixes the sample count
and runs unpaced. The trace stores timing, camera, resident bytes,
cumulative uploads and page counters, fallback, blends, direct submissions
and selected tiles per level. Timed runs and image captures are separate.

## River Tarn

After staging the game above, try the [M7 views](../../docs/journal/m7.md).

```powershell
& $game --d3d12 --shot flight --width 2560 --height 1440 --quality 2
& $game --vulkan --shot river
& $game --d3d12 --shot ravine --elevation 9 --azimuth 167 --wetness 0.6 --exposure 1.65 --quality 2
& $game --vulkan --shot ridge --cloud 0.94 --fog 1.8 --wetness 0.8
& $game --d3d12 --shot flight --benchmark 360 --width 2560 --height 1440
```

The 18-second flight climbs out of shade, circles the river and lands,
then reverses. Take over with WASD, arrows or right drag. **Q / E** move
down and up, **Shift** moves faster, **G** follows the ground or resumes
flight and **R** resets the camera. Start manually from `shade`, `ravine`,
`river` or `ridge`. Ground mode follows height and the waterline without
obstacle collision. The 256 m square and fixed outer hills are a rendering
study, separate from the playable document and save file.

| Player option | Range and default | What to look for |
| --- | --- | --- |
| `--azimuth`, `--elevation` | −360…360° from +Z towards +X, 2…88° up. Defaults 119°, 46° | Direction of light on foliage and the river |
| `--intensity`, `--exposure` | 0.1…4 and 0.1…6, both 1 | Light strength and fixed camera response |
| `--cloud`, `--fog`, `--wetness` | 0…1, 0…3, 0…1. Defaults 0.48, 1, 0 | Cloud cover, valley mist and glancing highlights |
| `--wind` | 0…5, default 1 | Freeze foliage and cloud motion at 0. Water continues to flow. |
| `--quality` | 0, 1 (default), 2 | Thin cloud slice with no bank mirror, balanced volumes, finer volumes and reflections |
| `--shadows` | `cached` (default), `live`, `proxy` | Update the wide map after 0.125 s of wind, redraw every frame, or redraw with simplified casters. Close shadows always update. |
| `--no-reflections` | Flag | Skip the extra mirrored bank pass and keep the reflected sky |
| `--no-cull` | Flag | Submit all static landscape regions as a reference. Tree instance culling still applies. |
| `--progress`, `--time` | 0…1 and 0…86400 seconds, both 0 | Set the flight pose and animation clock independently for captures |

Use `--capture build/flight.ppm --shot flight --progress 0.53 --time 9.54`
to sample a single point. The benchmark traverses the entire path in a
fixed number of frames. Run the [weather checks](tests/Weather.py) with
`python -I Examples/Engine.Meadow/tests/Weather.py d3d12`, then repeat
with `vulkan`. They require a staged player and hardware validation layers.

To keep a motion reference, use `--film FPS` with `--shot flight` and
`--capture`. It writes 18 seconds of consecutive binary P6 frames in
one file. The fixed step is independent of render speed. At 30 fps
the following command writes 540 frames, about 1.49 GB. Choose an
output file that can be overwritten. Use a single capture without
`--film` for `--progress` and `--verify`.

```powershell
& $game --d3d12 --shot flight --width 1280 --height 720 --quality 2 --supersample --film 30 --capture build/tarn.ppm
```

The [review clip](../../docs/journal/m7/river-tarn.mp4) encodes those
frames to H.264. Compare fine leaves in the original player when checking
motion. Compression loses detail.

## Play the same document in the editor

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Meadow -Api d3d12
```

With the live Alder Reach provider, press F1 and search for **Weather**.
Choose Midday, Last light or After rain. The [command host](../../docs/guides/ngin-editor-automation.md)
also exposes the nine lighting controls from azimuth through quality,
using the same names without the dashes. These preview settings do not
modify the document. River Tarn's cameras are in the standalone player.

Use **F5** for play. The game reads the current scene and live collision
recipes on play entry. Stop to discard simulated changes. To record just
the raised gate, select **Latch gate**, pause and use **Keep Pose**.
**F8** compares the detailed rendering with the small edit meshes.
Reopen with `-NoBuild` after staging. `-Lightweight` omits the native
extension and provides generic object movement only.

[Edit the gate's material graph and collision](../../docs/guides/ngin-editor-assets.md).
Try changing bark roughness on mesh 101 and pressing **Ctrl+Shift+R**
to reimport the proxy sources while retaining the override. Asset Save
writes recipes beside the scene. Bake produces an ordinary pack and
matching collision files for a standalone test. For a scene with exported
overrides, run the following from the repository root.

```powershell
$scene = 'Examples/Engine.Meadow/content/kit/alder.scene.json'
& $game --d3d12 --scene $scene --pack "$scene.baked.ngap"
```

Keep exported `.ngcl` files beside that scene and paired with the exact
baked mesh revision. The editor uses live recipes, independent of older
exports. Mesh 109 moves, so it requires a primitive or convex proxy.
Object IDs 1, 4 and 5 are the gate, log and survey target. Keep their
identities when editing this course.

## Verify the route

```powershell
& $ngin stage --project Examples/Engine.Meadow/Meadow.Replay.nginproj --configuration Release --output build/players/Meadow.Replay
.\build\players\Meadow.Replay\stage\bin\Meadow.Replay.exe --headless
& $game --d3d12 --replay
& $game --vulkan --verify --shot crown --supersample --capture build/crown.ppm
& $game --d3d12 --benchmark 240 --width 2560 --height 1440
```

The drawn replay advances one fixed tick per presented frame. To examine
the gate, add `--frames 175 --capture build/lift.ppm` to the replay.
Use `--shot meadow`, `edge`, `flowers`, `crown` or `marker` for fixed views.
`--verify` checks repeatability, a small camera shift and moving foliage.
The benchmark follows the authored camera keys, with eight warm-up frames.
See [the measurements](../../docs/plans/measurements/m6-review.md).

After staging the replay and running the editor launcher without
`-NoBuild`, run `python -I Examples/Engine.Meadow/tests/Parity.py`.
It opens a temporary copy in a live editor on Windows, drives the
[command host](../../docs/guides/ngin-editor-automation.md), checks
the simulated eye and win state, keeps and undoes a pose and verifies
a live collider change. The standalone command host uses generic play.
The separate replay executable needs neither a window nor a GPU.

## What the projects share

| Boundary | Shared with Briar | Owned by Alder Reach |
| --- | --- | --- |
| Authoring | Scene document, stable IDs, pack access, transforms, tint and editor command host | [Course and proxy sources](content/kit), [offline tree cook](content/README.md) and game roles |
| Simulation | World snapshots, fixed clock and platform input | [Game](src/Game.cpp), capsule queries, gate state and save file |
| Presentation | Graphics interfaces, shader bundles and editor [provider contract](../../Tools/NGIN.Editor/docs/scene-preview.md) | Ground, foliage, [preview module](preview/Preview.cpp), camera and tile inputs for the [Terrain renderer](../../Packages/NGIN.Renderer.Terrain/src/Renderer.cpp) |

The game and headless replay build independently of the preview plugin.
Only the plugin references NGIN.Editor. The full-detail pass takes transforms, object tint,
base colour, alpha, emission, metallic, roughness, normal strength and
cutoff from the effective pack and scene. It uses its own dense geometry
and maps. Check pivot, UV, map and template changes against the **F8**
proxy. Editing these does not regenerate the private models. The mesh
page's LOD and triangle counts describe the cooked proxy. The backdrop
uses fixed vegetation. The course and Briar share a moving sky and wind clock. The larger Basin
and Mere scenes exercise tile streaming.

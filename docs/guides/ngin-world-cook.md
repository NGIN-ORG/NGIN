# Cook and play Rowan Mere

Run these commands in PowerShell from the repository root after
[staging Engine.Meadow](../../Examples/Engine.Meadow/README.md#run-on-windows).
Use the source scene below to pick up saved editor changes.

```powershell
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
$scene = '.\Examples\Engine.Meadow\content\kit\mere.scene.json'
$world = '.\build\worlds\mere.ngworld'
& $game --scene $scene --world sector --cook-world $world
& $game --scene $scene --world sector --baked-world $world
```

Cooking runs on the CPU and exits before device creation. The second command
opens the window at the first saved camera key. Add `--shot flight` to follow
the camera track, or omit `--baked-world $world` to compare against live
generation. Save an edit, then rerun the cook at the same path. The report
includes the number of pages evaluated and reused, bytes written for new
chunks, the published size and a digest of the ordered index.

| Option | Meaning |
| --- | --- |
| `--world sector` | A 1,024 m square with 1,024 playable leaf pages and eight coarse horizon pages. Allow about 70 MiB for a clean cook. |
| `--world reach` | A 3,072 × 5,120 m rectangle with 15,360 playable leaves and twenty horizon pages. Allow about 1 GiB. Use a separate destination. |
| `--cook-workers 1..16` | CPU workers for evaluation and chunk writes. The default is four. |
| `--cook-budget-mib 1..65536` | Maximum additional scratch space for one cook. The default is 2,048 MiB. The preflight estimate includes the full tree quota of every changed chunk. |

These options require a directed v2 landscape. Legacy Basin, the synthetic
stress population and indoor demos keep their existing launch paths.
Do not combine a cook with `--headless`, which selects the game replay.

## What travels together

Pair the `.ngworld` index with its sibling `.ngworld.pages` directory.
The directory holds immutable content-addressed chunks. Preserve both
names when copying them. The Meadow viewer also uses the source scene for
its camera, lighting and objects, plus the staged asset pack and external
tree and material kit. Its loader checks the world identity, extent, input
fingerprint and pinned asset revisions, then validates every chunk before
opening the graphics device. A different seed, altered brush or replacement
asset requires a recook. Moving the camera or changing wind leaves the
terrain and population unchanged.

The [standalone CPU player](../../Examples/Engine.Meadow/tests/BakedPlayer.cpp)
needs just the index and chunks. It validates the world and reports ground
height and tree counts at an XZ coordinate. The following check builds it
without scene, renderer, editor, graph evaluator or generator dependencies.

```powershell
.\Examples\Engine.Meadow\tests\Check-WorldCook.ps1
& .\build\world-cook-checks\BakedPlayer.exe $world 0.25 0.25
```

The checks compare clean and incremental index and chunk bytes on one
Windows toolchain. They compare live and baked page geometry, walk a seam,
move a bend and undo it, cancel an active write, force an insufficient
budget and reject missing data, damaged chunks and an incompatible index.
The format is private to the Meadow example. It uses little-endian fields
and FNV-1a checksums for detecting accidental changes. Cross-toolchain
floating-point identity and authenticity of untrusted archives are outside
the scope of these checks.

## Storage and recovery

Each 128 m chunk groups sixteen 32 m leaves. Its first section contains
the 4 m terrain lattice and the owned tree records. Distant views read
this section alone. Closer views also read one or four 1 m grids with
terrain, normals, vegetation masks, road and water samples. Every surface
uses the same triangle diagonal. The cooker verifies shared borders, tree
ownership, page sizes, finite values and checksums before atomically
replacing the index.

Use **Ctrl+C** to cancel. A controlled cancellation or failed validation
keeps the previous index and removes newly written chunks. A process kill
can leave a `.cooking` directory inside the pages folder. After confirming
no publisher is running, remove only that empty lock directory and rerun
the cook. If the published index or payload itself is corrupt, choose a
fresh destination to rebuild from the saved scene.

An open reader keeps its current generation across a new publication.
Old chunks can also satisfy an undo without rewriting files. This means
the directory can grow beyond the reported published size. To compact
the set, cook once to a new path and validate it, close readers of the old
generation, then retire the previous index and its entire pages directory.
An incremental cook never deletes older generations automatically.

## Export a world for review

Use the [native editor](ngin-editor-world.md) to save a directed scene
and record at least one camera key. For a tour, record two or more
keys and keep the path inside the chosen extent. From the repository
root in a Visual Studio developer PowerShell with a built CLI, run

```powershell
$env:CC = 'clang-cl'
$env:CXX = 'clang-cl'
$cli = '.\build\dev\Tools\NGIN.CLI\ngin.exe'
& $cli stage --project Examples/Engine.Meadow/Engine.Meadow.nginproj --configuration Release --output build/players/Engine.Meadow
& $cli stage --project Examples/Engine.Meadow/Meadow.Replay.nginproj --configuration Release --output build/players/Meadow.Replay
.\Examples\Engine.Meadow\tools\Export-World.ps1 -Destination build/Review
```

The [exporter](../../Examples/Engine.Meadow/tools/Export-World.ps1)
defaults to Rowan Mere and the complete reach. Use `-Scene <path>` for
a different saved file. Use `-Extent sector` to test a smaller package.
The destination must be new. A successful export contains the staged
Windows players, kit, licenses, scene, baked data and a launcher. Only
the final step writes the launcher. Allow about 1.2 GB for the full
Mere package. The folder can move as a unit on Windows with the same
runtime and GPU requirements as the staged viewer.

```powershell
.\build\Review\Play.ps1
.\build\Review\Play.ps1 -Flight -Api vulkan
.\build\Review\Play.ps1 -Replay
```

The first command starts free exploration with Surface GI. The second
follows the camera track. The third runs the CPU route test without a
graphics device. It checks every chunk, verifies the landscape fingerprint
against the recorded asset revision and samples the camera and baked ground
at 60 Hz. It reports minimum ground clearance and a digest over the poses
and ground heights. Only the graphical player checks the external texture
files. The clearance test does not detect branches or scene-object collisions.
For a direct invocation use the following command.

```powershell
.\build\Review\bin\Meadow.Replay.exe --scene build/Review/world.scene.json --baked-world build/Review/world.ngworld
```

Running the graphical executable with `--headless` and the same scene
and index selects this route check too. Its original v1 game replay
remains available with no directed scene selected.

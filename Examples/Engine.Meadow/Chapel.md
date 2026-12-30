# Editing the woodland chapel

Open the [scene](content/chapel.scene.json) from a Windows checkout.

```powershell
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Chapel -Api d3d12 -LightsPanel
```

Select **West oak door** in the hierarchy and rotate it around Y. The hinge
stays fixed and the handle follows the wood. Each door has its own pivot.
In Play, **O** swings both leaves relative to their edited poses. The
altar moves with its cross and hanging cloth. Each of the eleven pews
can be placed independently, including the broken one in the east row.
The walls, vault, plinths, lamp housings and debris remain part of the
fixed building. Lighting controls affect the light sources separately.

Save and point the standalone player at the saved document to compare
the placement at both door angles.

```powershell
$game = './build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe'
$scene = 'Examples/Engine.Meadow/content/chapel.scene.json'
& $game --scene $scene --d3d12 --door 0
& $game --scene $scene --d3d12 --door 1
```

The scene's `chapelParts` flag makes the object list authoritative for
furnishings. Deleting the last instance of a part removes its triangles.
Each object's integer `chapelPart` selects a source in the generated kit.
Keys 1 and 2 identify the doors, 3 the altar, 4–9 the west pews and 10–14
the east pews. Objects can share a source key while retaining distinct IDs,
transforms and picking ranges. A pew's pivot is the nominal row centre at
floor level, so the slight built-in misalignment survives edits. The
generator consumes the same sequence of random values when parts are
added or removed, keeping the rest of the building unchanged.

Run the CPU regression from a configured Windows developer shell.

```powershell
./build/dev/Tools/NGIN.CLI/ngin.exe stage --project Examples/Engine.Meadow/Meadow.ArchitectureTests.nginproj --configuration Release --output build/m1011/chapel
./build/m1011/chapel/stage/bin/Meadow.ArchitectureTests.exe
```

The test compares vertices and indices against the original procedural
layout with closed and open doors. It also checks picking ranges, save
and reopen, duplication, deletion and an empty furniture list.

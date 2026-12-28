# M5.1 field notes · Two trees and a missing bit of wind

**28 December 2026 · Offline experiment on Windows.** Could a tree pass
through an artist's tools and come back ready to animate? We expected
unchanged geometry and an unchanged custom attribute on the leaves. Both
trees looked plausible from a distance. Only one of those checks passed
on the first try.

![A broad oak next to a young hazel, grey card and spheres](trees.png)

*Figure 1. Blender Cycles, static GLB imports. The one-metre card uses 18%
linear grey. Four metallic spheres vary roughness from 0.04 to 0.75. The
last sphere is diffuse. The hazel's actual height exceeded its recipe by
about 63 cm. Get bounds from the asset before placing it near a clearance
or building collision.*

![The underside of the oak canopy and bark at several branch junctions](crown.png)

*Figure 2. Same offline scene from 1.65 m above the ground. Follow the
abrupt changes in bark direction at the lower junctions. The leaf undersides
are nearly black in places. This static material lacks the generator's custom
lighting and wind shaders. Both images are Blender renders, outside NGIN.*

## What survived

We used [ProcThreeTree 2.30.2](https://github.com/SamG-Coder/ProcThreeTree/releases/tag/v2.30.2)
as a source of procedural geometry and maps. We checked the resolved species
name because an unrecognised name in a probe quietly produced the oak preset.
We used Three.js GLTFExporter with a static material for each of the two meshes.
Blender imported them and immediately exported the selected tree with custom
attributes enabled. The renders show the initial imports.

| Recipe | Seed | Requested / measured height | Generated leaves | Triangles before and after | GLB bytes |
| --- | ---: | ---: | ---: | ---: | ---: |
| English Oak | 334 | 10 / 10.042 m | 38,277 | 216,196 | 19,510,728 |
| Common Hazel | 117 | 4 / 4.625 m | 13,077 | 71,400 | 8,347,824 |

Both files retained bark and leaf vertex counts, three texture nodes per
imported material, double-sided surfaces, the leaf mask cutoff near 0.43
and the attribute names `_JOINT`, `_YOUNGSKIN` and `_WIND`. Blender warned
that a texture had multiple image nodes and it would use the first sampler.
We have yet to check texture equivalence, rigging, tangents, LODs, animation,
colliders or artist edits. These dense source meshes set no runtime budget.

### The failed round trip

We paired every leaf vertex by its exact mesh-local position, requiring a
one-to-one match. For each of four wind components we decoded the accessor
and rounded the result back to an unsigned byte. A mismatch in any component
counted once per vertex. We then changed only the incoming representation
of the wind vector and repeated the same export, import and comparison.

| Input → output | Oak vertices changed | Hazel vertices changed | Largest absolute component error |
| --- | ---: | ---: | ---: |
| Normalized 8-bit → normalized 16-bit | 112,260 / 229,662 | 38,202 / 78,462 | 0.004105 |
| 32-bit float → 32-bit float | 0 / 229,662 | 0 / 78,462 | 0 |

Blender classified the packed vector as `BYTE_COLOR`. The middle two
components changed in the packed run. This test does not isolate the
conversion stage or establish visible motion error. It does show why a
check for the presence of the attribute would have missed a change in
150,462 vertices. Keeping floats through authoring cost 12 more bytes per
leaf vertex in these GLBs. Try that first and pack once at cook time.
Compare animated tips and masks against the original before accepting a
production format. Keep the two seeds as regression fixtures.

## Reproduce the experiment

These [export](trial.mjs), [Blender](trial.py) and [comparison](compare.mjs)
scripts are lab records for this specific pair of trees. They assume the
listed versions, ordinary uncompressed accessors, unique leaf positions and
an OptiX device. They have no role in the engine build. The exporter only
handles the unscaled RGBA8 textures used here. Repeat the commands in PowerShell from the
repository root with Node 22.21.1,
GitHub CLI and Blender 5.3.1 (build `6dba84d904e6`) on the path.

```powershell
$lab = New-Item -ItemType Directory -Path (Join-Path $env:TEMP ([guid]::NewGuid().ToString()))
Copy-Item -Path docs/journal/m51-trees/*.mjs,docs/journal/m51-trees/trial.py -Destination $lab
Push-Location $lab
gh release download v2.30.2 -R SamG-Coder/ProcThreeTree -p threejs-tree-gen-2.30.2.tgz
$archive = 'threejs-tree-gen-2.30.2.tgz'
if ((Get-FileHash $archive).Hash -ne '6b47008f182c77ebae7cb2e9937502caaaee0a1b50706eed0ab3ae7d52ba40c7') { throw 'Archive mismatch' }
'{"private":true}' | Set-Content -Encoding ascii package.json
npm install --prefix . --ignore-scripts --no-audit --no-fund --no-save --package-lock=false three@0.187.0 ./threejs-tree-gen-2.30.2.tgz
foreach ($mode in 'packed','float') {
    New-Item -ItemType Directory $mode | Out-Null
    Push-Location $mode
    if ($mode -eq 'packed') { node ../trial.mjs } else { node ../trial.mjs --float-wind }
    blender --background --factory-startup --python-exit-code 1 --python ../trial.py
    node ../compare.mjs
    Pop-Location
}
Pop-Location
```

On the RTX 4080 we used 24 Cycles samples, denoising, AgX at −0.65 EV and a
33° sun. The fixed references support relative comparisons. We have no
photometric or HDR display calibration here. The script prints input digests
and creates renderings and per-mesh records in each scratch directory.
Repeated exports produced the same GLB digests and vertex results. The
rendered PNGs varied between runs. Use the numeric comparison for equality.

| Source GLB | SHA-256 |
| --- | --- |
| Oak, packed | `fab4f114b53c0c0a8a9793b01192351c5ec254babc4ec033c4d10bba9a564a4b` |
| Hazel, packed | `a1294d3b4eb5895b7e7d823455d2e6133efb19198c4e3c33f384a99006948224` |
| Oak, float | `b344c66e901e7e75e2fecb5ad88a311cf7ddafa11fc349b7e4c7c413b8ea8e2c` |
| Hazel, float | `0fa698871232f5fdeede68efbfd9911ebe591ce5990d8c7784dba61d2c0af22a` |

Generated tree geometry and textures by ProcThreeTree, © 2026 SamG-Coder
and contributors. Keep the [MIT notice](ProcThreeTree-LICENSE.txt) with the
files. No outside species scans, photographs or models were imported.

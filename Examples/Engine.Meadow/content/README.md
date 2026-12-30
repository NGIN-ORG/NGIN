# Alder Reach source kit

The [starter recipe](../tools/kit.mjs) writes a new authoring folder. The
checked-in `kit` holds editable originals. Regenerate into a **new folder**
to compare changes before bringing a part across. IDs 101–114 refer to
mesh parts. IDs 301–314 refer to their proxy textures. The scene uses named
objects with independent stable IDs. The crown of each tree inherits its
trunk transform. The ordinary NGIN.Assets cook supplies the portable proxies
for mesh inspection, collision, picking and the fallback renderer.

The dense trees are a private rendering resource for this example. The shared
pack and version 1 scene format stay unchanged. Keep [the notice](NOTICE.txt)
and [licence](ProcThreeTree-LICENSE.txt) with the cooked file.

## Reproduce the dense trees

Use the [M5.1 source recipe](../../../docs/journal/m51-trees/README.md) with
Node 22.21.1, Three.js 0.187.0 and threejs-tree-gen 2.30.2 installed in the
isolated experiment directory. Run `node ../trial.mjs --float-wind` from its
`float` subdirectory. Blender is optional for generating the source GLBs.
Use the float inputs before Blender re-export. From this checkout run the
following with the path to those two files.

```powershell
node Examples/Engine.Meadow/tests/Cook.mjs $floatDirectory
node Examples/Engine.Meadow/tools/cook-trees.mjs $floatDirectory build/trees.bin
node Examples/Engine.Meadow/tools/kit.mjs build/new-kit
```

The converter accepts only the trial's untransformed static meshes, embedded
unfiltered RGBA8 PNGs, tightly packed attributes, expected material names and
triangle lists. It rejects rigs, declared extensions, missing parts, invalid
indices and wind data that cannot recover the original bytes. It retains
linear vertex colour, normals, UVs and all four leaf wind channels. It omits
young bark, joint metadata and the roughness map. The material parameter
supplies roughness. Tree bark UVs repeat. Alpha coverage starts at 0.43.

`ALDER001` is followed by four records in stable order, oak bark and leaves,
then hazel bark and leaves. Each record contains little-endian uint32 ID,
vertex count, index count, 20 bytes per vertex, uint32 indices, 512² RGBA8
sRGB albedo and a linear tangent-space normal map. Vertex positions and UVs
use signed 16-bit integers scaled by 2048 and 1024 respectively. Normals
use three signed bytes scaled by 127. RGB uses three bytes scaled by 128.
The last four bytes hold wind. SHA-256 of the supplied file is
`cfdaabf8f7a7375722d20c25cd93c29c40dd876c9faab96c5b6267319d885f6d`.

## Alder Basin surfaces

The two Basin renderers read the same four private BC files beside
`trees.bin`. The [notice](NOTICE.txt) lists the original ambientCG sources
and CC0 terms. The [recipe](../tools/Cook-Surfaces.ps1) pins archive
SHA-256 hashes. The committed files work offline. To reproduce them
outside the source tree, run in a Windows developer PowerShell with
clang-cl, the Windows SDK and Python for the optional test.

```powershell
.\Examples\Engine.Meadow\tools\Cook-Surfaces.ps1 -Cache build/surface-cache -Output build/recooked-basin
python -I Examples/Engine.Meadow/tools/test-surface-cook.py build/surface-cache/SurfaceCook.exe
Get-FileHash build/recooked-basin/*.bin
```

By default the script caches downloads in `build/surface-cache` and
replaces the four files under `content`. The first run needs network
access. It checks each downloaded archive before extraction. Investigate
any changed upstream revision before updating a hash.

| File | Material order | 4096² colour |
| --- | --- | --- |
| sward.bin | Grass001, Ground023, Ground036 | grass |
| outcrop.bin | Ground058, Moss001, Rock014 | rock |
| wood.bin | Bark001, Bark010, LeafSet016 | oak leaves |
| spray.bin | Four procedural shoots grown from LeafSet016 | none |

Each of the first three files contains three sets. Each set stores BC7
sRGB colour with opacity (2048² unless listed above), BC5 XY normals
(2048², OpenGL convention) and linear BC7 ambient occlusion, roughness
and height in RGB (1024²). Missing occlusion is white. Bark001 keeps the
physical aspect of its original rectangular scan through UV scaling.
The branch file contains one 2048² BC7 sRGB cutout. There are no headers.
The [loader](../../../Packages/NGIN.Renderer.Terrain/src/Surfaces.inl) knows the exact dimensions and checks
length. Each map runs from the largest mip down through 1×1 in 16-byte
blocks, with at least one 4×4 block per level and no row padding on disk.
The compressed set takes 169,171,008 bytes before a profile limits mips.

[SurfaceCook](../tools/SurfaceCook.cpp) decodes through Windows Imaging
Component. It filters colour in linear light and renormalises normals.
At each masked mip it preserves area at the colour and shadow threshold
of 0.43. [SprayCook](../tools/SprayCook.cpp) grows the branch atlas offline.
The terrain uses height for blending layers. Leaves use it as an
approximation of thickness. No measured transmission map is implied.

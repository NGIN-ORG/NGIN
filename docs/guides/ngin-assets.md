# Cook and read an asset pack

[NGIN.Assets](../../Packages/NGIN.Assets/) is the first offline cooking
fixture for [engine change 03](../plans/ngin-engine-foundations.md#first-six-changes).
It puts two indexed meshes and two textures in one portable pack. A player
can look them up by persistent ID without parsing source files.

## Build the fixture

Run from the repository root with a C++23 compiler. On Windows use an x64
Visual Studio developer shell and add `-DCMAKE_CXX_COMPILER=clang-cl` to
the configure command.

```sh
cmake -S Packages/NGIN.Assets -B build/assets -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/assets
ctest --test-dir build/assets --output-on-failure --no-tests=error
```

The tests leave `build/assets/tests/scratch/clean.ngap` and an edited
`incremental.ngap`. To cook the original assets directly from PowerShell,
run these commands.

```powershell
$inputs = (Get-ChildItem Examples/Engine.Scene/content -Filter '*.asset.json').FullName
.\build\assets\ngin-asset-cooker.exe --output build/assets/demo.ngap @inputs
```

On Linux the equivalent command accepts a shell glob.

```sh
./build/assets/ngin-asset-cooker --output build/assets/demo.ngap Examples/Engine.Scene/content/*.asset.json
```

Run it twice. The second invocation should report four reused assets.
A change to the palette recooks the tree and its texture, leaving the
quad and its checkerboard reusable. Either cook must produce the same bytes
as a clean cook of those sources. The previous pack serves as a disposable
local cache. The cooker validates it before reuse, checks its replacement
with the runtime reader and publishes via Base's atomic write helper.
A failed cook preserves the previous output.

## Cook in memory

Host tools can select the optional `Cooking` library from `NGIN.Assets`
and include [Cook.hpp](../../Packages/NGIN.Assets/include/NGIN/Assets/Cook.hpp).
Pass a filesystem, an ordered span of source paths and optionally a prior
pack's bytes to `NGIN::Assets::Cook`. The result owns the validated pack,
the IDs in input order and a count of reused entries. Keep its bytes alive
while using a borrowed `PackView`. A malformed prior pack triggers a clean
cook. A bad source returns a diagnostic. This API never publishes files.
The CLI uses the same implementation before replacing the output.
The default runtime library remains independent of IO and serialization.

Use `NGIN::Assets::CookOverrides` to apply a span of resolved
`MeshOverride` records to an immutable pack in memory. Each record supplies
one existing mesh ID, the base texture ID, a complete material, a local
pivot in metres and two positive UV scale factors. Every vertex is rebased
by subtracting the pivot before scaling its UVs. The cook validates texture
references and numeric ranges, rejects duplicate mesh targets, updates
affected revisions and returns an owned byte vector in ordinary NGAP v1
format. Source bytes and unrelated revisions stay unchanged. Discard old
meshlet and collision sidecars for a modified mesh and cook them against
its final revision. The editor uses this API for its non-destructive
[material and mesh workflow](ngin-editor-assets.md).

## Select the package

Use the existing [generator action](generators.md) for a project that owns
source assets. The two selections below belong inside the project root.

```xml
<Uses>
  <Package Name="NGIN.Assets" Version="0.1" />
</Uses>
<Generate Using="NGIN.Assets/CookAssets" Version="0.1">
  <File Include="content/**/*.asset.json" />
</Generate>
```

The action declares a single file output `generated/content.ngap` relative
to its action output directory. It takes no options. The generator runs
on the host. A reader-only product can omit `Generate` and consume an
existing pack. The generator does not automatically stage the file.

For a project built with `--output` set to the `out` folder **inside
that project**, add this sibling of `Generate` to stage the generated pack.

```xml
<Stage>
  <File From="out/actions/generated/content.ngap" To="content.ngap" />
</Stage>
```

`ngin run` can then open `content.ngap` from the default stage working
directory. The current [Stage contract](../reference/project-manifest.md#stage-and-publish)
resolves `From` relative to the project. Changing the output location
requires updating this path too. There is no action-output placeholder
for project stage files.

## Source assets and provenance

All four fixtures are original geometry and hand-authored color values
created for this repository and distributed under its
[Apache-2.0 license](../../LICENSE). No external art or importers are
required. They test data transfer and dependency tracking. Art-direction
reference approval for the forest is still open.

| ID | Source | Data | Dependency |
| --- | --- | --- | --- |
| 101 | [Quad](../../Examples/Engine.Scene/content/quad.asset.json) | One metre square, four vertices and two triangles | 201 |
| 102 | [Tree](../../Examples/Engine.Scene/content/tree.asset.json) | 3.2 m conifer with box trunk and pyramid crown | 202 |
| 201 | [Checker](../../Examples/Engine.Scene/content/checker.asset.json) | 2 × 2 amber and cream checks | None |
| 202 | [Palette](../../Examples/Engine.Scene/content/palette.asset.json) | Two swatches for bark and leaves | None |

Each `.asset.json` declares `version` 1 and a unique positive unsigned
64-bit `id`. Move the file with its ID intact. Assign a new ID when
duplicating it. A `mesh` stores a texture ID, interleaved XYZ UV floats
in metres and zero-based triangle-list indices. An `rgba8` image stores
positive width and height and four linear byte channels per pixel, in
row order. Source metadata stays in the source files.

The cooker sorts the table by ID and excludes paths and timestamps.
Each 64-bit revision incorporates the exact source bytes, recipe and
pack versions and all referenced texture revisions. Keep
line endings stable across checkouts. Version 1 has one portable profile
and no platform-dependent conversion. FNV fingerprints and checksums
detect ordinary changes and accidental damage. They provide no
authentication. Use a trusted build cache.

## Author a material

A mesh can include this optional member alongside `texture`. Keep the mesh's
`texture` ID as its base colour map. IDs 203 and 204 in this example require
two additional `rgba8` assets in the same cook.

```json
"material": {
  "template": "standard",
  "baseColor": [0.82, 0.73, 0.65, 1],
  "roughness": 0.68, "metallic": 0.1,
  "normal": 203, "normalScale": 0.8,
  "orm": 204, "occlusion": 1,
  "emission": [0, 0, 0], "cutoff": 0.25
}
```

Omit any material field to use its default. `standard` is the default
template. `foliage` adds transmission and `unlit` skips lighting.
Without a material the original palette shading and pack encoding remain
unchanged. All colours are linear, including base map RGB. Normal maps
encode tangent-space XYZ from negative one to one with positive Y up.
ORM packs occlusion, roughness and metallic into red, green and blue,
following [glTF channel conventions](https://registry.khronos.org/glTF/specs/2.0/glTF-2.0.html#materials).
Roughness and metallic multiply the map channels, so set metallic to one
for a texture controlling the full range. Occlusion controls map strength.

The [parameter block](../../Packages/NGIN.Assets/include/NGIN/Assets/Material.hpp)
defaults to white, zero emission, roughness 0.72, metallic and alpha cutoff
zero and both map strengths one. Factors range from zero to one except
normal strength (up to 8) and each emission channel (up to 65504).
The cooker rejects unknown material keys, broken references and invalid
ranges. NGAP mesh kind 3 appends the three 16-byte parameter rows, two
64-bit optional texture IDs (zero means absent), a 32-bit template tag
and a zero reserved word. Read the validated instance from `MeshView::material`.

### Filter a texture

Use [Downsample](../../Packages/NGIN.Assets/include/NGIN/Assets/Mip.hpp)
to build a linear RGBA8 mip level. Pass its `View()` into the next call
until both dimensions reach one. Each step halves both dimensions,
rounds down and clamps each to at least one. Fractional texel coverage
preserves the area of odd-sized inputs. Choose a role for each use of a
texture. `BaseColor` weights RGB by alpha and outputs straight colour.
`Normal` renormalizes the filtered vector and falls back to positive Z
when opposing normals cancel. `Orm` averages all channels independently.
The result owns its storage. The view borrows it.

## Read the result

Include [Pack.hpp](../../Packages/NGIN.Assets/include/NGIN/Assets/Pack.hpp).
The application owns the backing bytes, for example through a Base
`IO::FileView`. Keep them immutable and alive while using any views.

```cpp
auto InspectTree(std::span<const NGIN::Byte> bytes) -> bool
{
    const auto pack = NGIN::Assets::PackView::Open(bytes);
    if (!pack) return false;
    const auto tree = pack->Mesh({102});
    return tree && pack->Texture(tree->texture).has_value();
}
```

Use `Count()` and `IdAt(index)` to enumerate every cooked ID in ascending
order, including assets the current scene does not reference. Out-of-range
indices return an empty optional.

Opening a pack validates the header, sorted table, contiguous bounds,
checksums, texture dependencies, dimensions, finite vertices and index
ranges. Failure returns an error string. Typed lookups use binary search
and return empty for absent IDs and wrong kinds. Neither operation
allocates. The renderer owns uploads and any GPU-specific row padding.

The [binary layout](../../Packages/NGIN.Assets/src/Format.hpp) targets
little-endian systems with IEEE 754 floats and packs smaller than 4 GiB.
The cooker parses all source documents and builds the output in memory.
The reader validates every chunk at open. Large-world streaming, external
import formats, scene object identity and editor round trips are separate
roadmap work.

## Cook collision proxies

The optional collision pass reads an existing mesh and writes a separate
`.ngcl` file with owned query geometry. Run the fixture tests first, then
cook the trunk and crown as separate convex parts.

```sh
./build/assets/ngin-asset-cooker --collision build/assets/tests/scratch/clean.ngap 102 build/assets/tree.ngcl compound
```

The last argument chooses `box` (default), `sphere`, `capsule`, `hull`,
`compound` or `triangles`. The cooker validates the new file in memory
before atomically replacing its destination. Stage both the pack and
sidecar. Rebuild the sidecar when the mesh revision changes, including
changes inherited from textures.

[Collision.hpp](../../Packages/NGIN.Assets/include/NGIN/Assets/Collision.hpp)
is available through the default `NGIN.Assets` library. Call `InspectMesh`
on a `MeshView` or `IndexedGeometry` for local bounds, source bytes,
material count, topology diagnostics and a suggested starting shape.
Boundary and winding counts use source indices, so split UV seams count
as boundaries. UV degeneracy is available on packed meshes.

| Shape | Fitting method and limits |
| --- | --- |
| Box | Axis-aligned bounds with a 1 mm thickness on flat axes. |
| Sphere | Centre of the bounds and distance to the farthest vertex. |
| Capsule | Longest bounds axis, maximum radial distance and shortened centre segment where the end caps still cover the points. |
| Hull | One convex solid. Requires noncoplanar points and can close openings. |
| Compound | Partition disconnected components, split at re-entrant face planes and fit a hull per piece. Designed for small, closed collision sources with up to 8,192 input triangles. Simplify dense render geometry first. |
| Triangles | Two-sided static surfaces. Explicitly rejected for moving bodies. |
| Custom | Supply an ordered span of artist-authored parts via `CollisionOptions::custom`. The CLI only generates automatic shapes. Keep this recipe separately for reimport. |

Build a candidate in memory with `BuildCollision`, then use `CookCollision`
on the final pack with the same options. The default limits are 16 parts and
64 vertices per hull. The maximums are 128 and 256. A failure returns a
diagnostic instead of closing a hole to meet a budget. A connected arch
in the [fixture](../../Packages/NGIN.Assets/tests/CollisionTests.cpp)
needs three hulls to leave room for a capsule. Inspect the result on your
own geometry. Complex, non-manifold or noisy surfaces may need a custom
proxy. For moving concave objects set `moving = true` and choose `Compound`
or supply a custom set of convex parts.

`CollisionStats` counts explicit proxy vertices, triangles and active shape
storage. For a single automatic shape, `fitError` measures the deepest
source vertex or triangle centroid inside the proxy in metres. This
sampled measure can miss small gaps. Custom recipes and multi-part outputs
leave it at zero. Author custom parts in local metres before applying the
recipe scale. Give each persistent part a unique nonzero `id`. Part order,
identity, layer, enabled state and trigger status survive re-cooking.
New source meshes must keep those intended parts aligned. The cook cannot
infer artist intent if the underlying geometry moves.

### Query a placed instance

Use the same collider across render LODs, animation and streaming changes.
`ReadCollision` validates the mesh ID, revision, format, checksum and shape
data. It returns owned geometry. `TransformCollision` places a copy in the
chosen simulation frame, correcting mirrored winding. Rotated boxes become
hulls. Round shapes conservatively expand under nonuniform scales and shear.
Apply the transform to the original local proxy at each new pose.

```cpp
using namespace NGIN;
using V = Math::Vector3F;

auto BlocksPath(const Assets::Collision& placed) -> bool
{
    const V feet{0, .25f, 2}, head{0, 1.65f, 2}, travel{0, 0, -4};
    const auto hit = Assets::SweepCapsule(placed, feet, head, .22f, travel);
    return hit.has_value();
}
```

The segment endpoints are the centres of the capsule hemispheres. Both
`Raycast` and `SweepCapsule` take a finite displacement. A hit includes
the earliest travel fraction, surface point, outward normal and part index.
Initial overlap gives fraction zero. For translating obstacles use relative
displacement and add the obstacle's displacement times the hit fraction
to the returned point. Rotating obstacles need updated poses between
simulation steps. Queries skip disabled parts and, by default, triggers.
Use `CollisionFilter` to select layer bits and include triggers.

The query implementation uses bounds rejection and closest-point
conservative advancement against primitives and individual triangles.
It provides contact queries without a rigid-body solver or spatial index.
The application owns response and world-level broad-phase selection.
The little-endian NGCL v1 payload stores the mesh identity, revision,
fit metric, part records and explicit geometry. It follows the same
trusted-content model as NGAP.

## Cook optional meshlets

The standalone cooker accepts an existing pack, a mesh ID and an output path.
Run this after the fixture tests above.

```sh
./build/assets/ngin-asset-cooker --meshlets build/assets/tests/scratch/clean.ngap 102 build/assets/tree.ngml
```

The command writes a separate file for the exact ID and revision. It reads
the recipe back before publishing it atomically. The original pack, its v1
format and the single-output `CookAssets` action are unchanged. A product
using this optional file must stage both files. A texture edit changes the
mesh revision and invalidates the old sidecar.

Use [Meshlets.hpp](../../Packages/NGIN.Assets/include/NGIN/Assets/Meshlets.hpp)
to build from a `MeshView` or `IndexedGeometry`, cook into bytes with
`CookMeshlets` or load the sidecar with `ReadMeshlets`. The latter returns
owned arrays. Vertex positions, UVs and other attributes still come from
the original mesh. The example below uses the same pack and mesh ID as
the command above.

```cpp
auto DecodeTree(const NGIN::Assets::PackView& pack, std::span<const NGIN::Byte> recipe)
    -> NGIN::Assets::MeshletResult
{
    return NGIN::Assets::ReadMeshlets(pack, {102}, recipe);
}
```

Each `Meshlet` is one connected patch of triangles sharing a material.
Packed meshes use their texture ID. Raw indexed input can supply a
material ID per triangle. Shared edges must have opposite winding.
Repeated or zero-area triangles, more than two faces per edge, invalid
indices and non-finite positions fail. Vertex identity is the original
index, including at a UV seam. Positions remain unquantized.

Choose one record per patch from
`levels[firstLevel .. firstLevel + levelCount)`. Offset zero is the
original resolution. Coarser records collapse interior edges to existing
vertices, keeping patch boundaries fixed. A candidate must preserve the
local topology and winding. The surviving faces must stay within 60° of
their original normals. The resulting hierarchy is a chain per patch.
It can stop early, especially on thin strips or seam-heavy models.
Each patch can choose its own level without introducing new border
cracks. Existing gaps between independently authored meshes remain.

For an indexed draw, use `firstIndex` and `indexCount` to address
`indices` in the original vertex stream. For a mesh shader, read the
same range of `localIndices` and resolve each 8-bit corner through
`vertices[firstVertex + localIndex]`. The two paths reconstruct the same
ordered triangle stream per patch. Spatial grouping can reorder faces
across patches. Use this representation for opaque geometry.

`MeshletOptions` defaults to 64 vertices, 124 triangles, four levels and
zero deformation. Choose a budget appropriate for the device profile
when cooking through the API. The supported ranges are 3–256 vertices,
1–256 triangles and 1–16 levels. The optional deformation radius is an
object-space displacement bound in metres. The AABB covers the original
patch and expands on each axis by this radius. For a simplified level,
`error` bounds the largest distance from any source vertex to its
surviving representative, including up to twice the deformation radius.
Bounds round outwards and error never decreases across levels.
The host still owns GPU upload, level selection, culling and draw calls.

The little-endian `NGML` v1 recipe stores magic, version, checksum and
patch count as four 32-bit words, then 64-bit asset ID and revision and a
32-bit deformation radius. Each patch starts with 16-bit face and level
counts, followed by ordered 32-bit source triangle numbers. Each lower
level stores a 16-bit step count and a pair of 8-bit local vertex IDs for
each directed collapse. Loading validates the partition, checks the
collapses and expands the two index streams. The checksum covers all
bytes from the patch count onward. Use the same trust rules as for NGAP.

Further reading covers [mesh shader sizing](https://gpuopen.com/learn/mesh_shaders/mesh_shaders-optimization_and_best_practices/)
and [locking borders during simplification](https://github.com/zeux/meshoptimizer#advanced-simplification).
NGIN uses its own partitioner and simplifier.

Run `./build/assets/tests/NGINMeshletTests --measure` for a CPU fixture
with 32,768 triangles on a corrugated two-material grid. The following
sample means cover six builds after one warmup on an i7-13700KF in Release.
They include validation, partitioning and creation of both index streams.

| Maximum levels | Patches | Level records | Coarsest triangles | Windows clang-cl | WSL GCC 15.2 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 360 | 360 | 32,768 | 4.94 ms | 3.08 ms |
| 4 | 360 | 1,022 | 9,122 | 59.88 ms | 56.98 ms |

The largest cost in this fixture is selecting and validating collapses.
Use offline cooking for static geometry. The figures exclude file I/O,
recipe loading and GPU work.

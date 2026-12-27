# Cook and read an asset pack

[NGIN.Assets](../../Packages/NGIN.Assets/) is the first offline cooking
fixture for [engine change 03](../plans/ngin-engine-forest.md#first-six-changes).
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
pack versions and the referenced texture revision when present. Keep
line endings stable across checkouts. Version 1 has one portable profile
and no platform-dependent conversion. FNV fingerprints and checksums
detect ordinary changes and accidental damage. They provide no
authentication. Use a trusted build cache.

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

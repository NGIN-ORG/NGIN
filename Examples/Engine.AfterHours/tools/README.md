# After Hours asset cook

Run these commands at the repository root before staging the player. Use an
external Python interpreter with NumPy and Pillow. The tested versions were
Python 3.12, NumPy 2.3.5 and Pillow 13.0.0. The game has no Python dependency.

```powershell
python -B Examples/Engine.AfterHours/tools/Cook.py
python -B Examples/Engine.AfterHours/tools/TestCook.py -v
```

The first run downloads about 581 MB. Subsequent runs reuse verified files
in `%TEMP%/NGIN-m89-assets`. Use `--cache <folder>` for durable storage,
`--offline` to prohibit downloads, or `--only boombox rain_glass` to update
selected assets. The staging manifest uses the default output directory,
`build/m89/assets` (about 1.51 GiB). Use `--out <folder>` for a separate
experiment. The tests read the full cook at its default location.

After updating from M8.9, run the **full** cook again before staging either
player or editor. `--offline` works with the existing source cache. The old
model packs used an unbound texture channel as ambient occlusion.

[Assets.json](../content/source/Assets.json) locks the glTF, buffers, texture
maps and droplet archive by URL, byte count and checksum. The Poly Haven MD5
values come from the provider's [file API](https://polyhaven.com/our-api).
The ambientCG archive uses a locally recorded SHA-256. A changed download
requires reviewing the source, its license, and the affected placements.
The staged [NOTICE](../content/source/NOTICE.txt) lists creators and sources.

## Layout and lighting

`bounds.json` reports transformed bounds, material resolution, part order,
triangle counts and authored tile size in metres where available. Positions are
right handed and Y-up. The exporter keeps glTF UVs, bakes the node hierarchy
and corrects winding for mirrored instances. Some kits contain multiple
variants or nonstandard scale. For example, the shop places the steel frame
shelves at one tenth of the supplied scale.

`AHM1` is local to this example. All integers and floats are 32-bit little
endian. Names occupy 96 bytes, UTF-8 encoded and zero padded.

- The header contains the four magic bytes, material count and part count.
- A material holds a name, width, height and three consecutive RGBA8 images
  with no mip levels. The first is sRGB base color with linear opacity.
  The second is a tangent-space OpenGL normal. The last contains linear
  ambient occlusion, roughness, metallic and an emission mask in that order.
- A part holds a name, material index, vertex count and index count.
  Vertices store position XYZ, normal XYZ and UV as floats. Unsigned indices
  are part-relative triangle lists. A surface has one material and no parts.

## Material audit

The 35 pinned glTF sets contain 57 material records. None declares
`occlusionTexture`, so their cooked occlusion is 255 (unoccluded).
In particular, the red channel in the bin and speaker maps is nearly black.
The [glTF material specification](https://github.com/KhronosGroup/glTF/blob/main/specification/2.0/Specification.adoc#additional-textures-occlusion)
binds roughness through green and metalness through blue. Only an explicit
occlusion binding makes red meaningful, even when both slots use the same
image. Its linear strength interpolates from unoccluded to the sampled red
value. The six standalone surface scans explicitly declare packed ARM and
retain their authored red channels.

The cook multiplies roughness and metalness by their material factors.
The hanging lamp cover has a constant linear base colour, converted to
sRGB for the pack. Textured colours in this set have unit RGB factors.
Texture coordinates use the first UV set. The 56 bound normals have unit
scale and the speaker uses the original normal supplied separately.
The cook rejects unsupported UV transforms, tints and normal scales.

The nine masked or blended materials get their missing opacity from the
original sources and keep the base alpha factor. AHM1 carries this mask
but has no per-material blend mode, transmission, IOR or specular extension
fields. The shop controls lamp intensity and tint, using the strongest
linear emission channel as its fixture mask. Secondary materials listed in
`halfSize` use a half-resolution level.

For rain on glass, base alpha carries normalized droplet height.
Wrapped differences of the original 16-bit relief provide smooth normals at
a stronger scale than the supplied 8-bit normal allows.

## Optional lettering rebuild

Three small checked-in meshes allow staging without Blender. To regenerate
them, first cook `metal_plate` and then run Blender 5.3 from the repository root.

```powershell
blender --background --factory-startup --python-exit-code 1 --python Examples/Engine.AfterHours/tools/Signs.py
```

The script verifies the Tilt Neon font in `build/m89/TiltNeon.ttf`, fetching it
from Google Fonts when absent. It converts the three labels to centred,
front-facing (+Z) geometry one metre wide with a 10 mm depth and bevel.
The housing uses the reduced metal scan with a fully enabled emission mask.
Run the tests again after a lettering change to catch tight corners where a
wide bevel can fold over.

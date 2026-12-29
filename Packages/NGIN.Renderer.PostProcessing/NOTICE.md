# NGIN display transforms

The analytic Neutral view in shaders/Color.hlsli adapts the
[Khronos PBR Neutral reference](https://github.com/KhronosGroup/ToneMapping/blob/main/PBR_Neutral/pbrNeutral.glsl)
by the Khronos Group under Apache 2.0. NGIN uses HLSL, rearranges the
compression and desaturation arithmetic and adds sRGB encoding.
The Apache license ships in LICENSE.

The two RGBA16F tables contain sampled outputs from
[Blender's OpenColorIO configuration](https://github.com/blender/blender/blob/main/release/datafiles/colormanagement/config.ocio)
for scene-linear Rec.709 to the sRGB display. The bake uses the base AgX
and ACES 2.0 views without a creative look. AgX originated with Troy
Sobotka and the Blender configuration credits Zijun Eary Zhou, Mark
Faderbauer and Sakari Kapanen for further development.
[ACES](https://acescentral.com/) is the Academy Color Encoding System.
NGIN approximates these transforms for real-time display. The tables do
not represent a certified ACES pipeline.

The reference bake used Blender 5.3, OpenColorIO 2.5.0 and config.ocio
SHA-256 dbf2bf12d2b48733e0c1e6d0dd71357e715f26bc7dece93a5e8653073bc4c774.
See tools/BakeViews.py in Packages/NGIN.Renderer.PostProcessing.

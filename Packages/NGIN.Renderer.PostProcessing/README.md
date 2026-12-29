# NGIN.Renderer.PostProcessing

The [player and editor guide](../../docs/guides/ngin-post-processing.md)
covers the scene contract, controls, test chart and captures.

Create one `NGIN::Renderer::Display` per camera and set its trusted stage
directory. After lighting and temporal resolve, call `Prepare` with the
HDR texture in FragmentRead, the actual raster extent, base exposure
without EV compensation, and a completed frame slot in [0,2]. It leaves
HDR in FragmentRead. Bind the returned parameters, LUT, meter and bloom
in the order of `DisplayBindings::layout` at slots 5 through 8. The caller
owns the final SDR render pass and any dithering. The vertex shader passes
the output of `ReadDisplay` from Display.hlsli to the pixel shader.
Color.hlsli expects a linear clamp sampler named `linearClamp`.

[Meadow](../../Examples/Engine.Meadow/shaders/Finish.ps.hlsl) and
[Quay](../../Examples/Engine.Quay/shaders/Display.ps.hlsl) combine the
transform with their existing resolve. The
[example adapter](../NGIN.ExampleShaders/) builds the two separate shader
bundles with depfiles for includes outside the local project. Neither
renderer requires an editor or an OpenColorIO installation.

Stage the two data files and [notice](NOTICE.md). Each table has 64³
RGBA16F samples, R fastest, then B, then G. The shaper maps 0 through
127.9921875 in each linear channel. Higher values clamp. The tables
already encode sRGB. Neutral uses analytic sRGB encoding and the two
legacy options keep their original power law.

To regenerate use Blender's Python with PyOpenColorIO available. Pass
`tools/BakeViews.py` the absolute path to the matching Blender
`datafiles/colormanagement/config.ocio` and keep its sibling LUTs intact.
Add `--check` to compare without writing. Check the chart on both APIs
before accepting an updated transform.

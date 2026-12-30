# M10.11 diffuse transport check

30 December 2026 · Windows 11 · D3D12 · GeForce RTX 4080

**The dark brick corner benefits from fresh directions.** Moving from one
batch to eight reduced mean absolute luminance error by 46%. At 64 batches
the reduction reached 84%. The large dark patch in the first panel
disappears as more directions contribute. The shutter is closed, and
direct light alone gave zero across this crop.

Each strip shows **1, 8 and 64 GPU batches, then the CPU estimate**, left
to right. They plot diffuse indirect light only. The gain is fixed across
each row and deliberately high to make low-light structure visible.

![Storeroom brick corner rendered with 1, 8 and 64 batches and a separate CPU path trace](../../journal/m1011/reference-corner.png)

**The colour lab retains an energy deficit.** Extra samples smooth the
rear wall. Mean indirect luminance at 64 batches is still 14.4% below
the two-bounce CPU estimate. A control on the same CPU paths reproduced
most of the first-bounce deficit by limiting each incoming RGB channel to
4, as [SurfaceSolve](../../../Packages/NGIN.Renderer.Lighting/shaders/SurfaceSolve.hlsli)
does. The black metal sphere has no diffuse response in this view.

![Colour lab rendered with 1, 8 and 64 batches and a separate CPU path trace](../../journal/m1011/reference-lab.png)

## Measurements

Mean absolute error (MAE) and root mean square error (RMSE) use linear
luminance Y with weights 0.2126, 0.7152 and 0.0722. Block MAE compares
8 × 8 means, making broad patches easier to separate from fine texture.
Each view contains 10,240 pixels and 160 non-overlapping blocks.

| View | GPU batches | Mean Y | Pixel MAE | Pixel RMSE | Block MAE |
|---|---:|---:|---:|---:|---:|
| Corner | 1 | 0.00009414 | 0.00005903 | 0.00007080 | 0.00005772 |
| Corner | 8 | 0.00010836 | 0.00003188 | 0.00004027 | 0.00003061 |
| Corner | 64 | 0.00010213 | 0.00000971 | 0.00001463 | 0.00000399 |
| Lab | 1 | 0.110011 | 0.023370 | 0.030021 | 0.022057 |
| Lab | 8 | 0.109888 | 0.019828 | 0.024251 | 0.019624 |
| Lab | 64 | 0.110528 | 0.018659 | 0.021536 | 0.018659 |

| View | Path | First bounce Y | Second bounce Y | Total Y |
|---|---|---:|---:|---:|
| Corner | CPU | 0.00008575 | 0.00001445 | 0.00010020 |
| Corner | GPU, 64 batches | 0.00008571 | 0.00001642 | 0.00010213 |
| Lab | CPU | 0.100905 | 0.028282 | 0.129187 |
| Lab | GPU, 64 batches | 0.085065 | 0.025463 | 0.110528 |

Limiting the CPU first bounce moved the lab mean from 0.100905 to
**0.084432**, within 0.75% of the GPU first bounce. The corner first
bounce was unchanged. This control isolates the cost of clipping
bright paths. It leaves the second bounce and all main CPU estimates
unclipped. A useful next experiment is to vary the limit and check
both energy and isolated bright pixels at equal ray budgets. These
two views alone cannot establish a safe global setting.

## Method and limits

* Both paths use the same scene objects, lights, camera and opaque geometry.
  The lab uses key zero. The workshop uses a scratch copy of key zero with
  eye (2.1, 1.95, −5.43), yaw 2.26, pitch 0.1 and vertical FOV 0.83 radians.
  The storeroom divider and east wall make a repeatable dim corner.
  Both runs use the 128 × 80 crop at (96, 50) in a 320 × 180 view.
* Capture the GPU's scene-linear RGBA16F output with the surface cache
  enabled and disabled. Subtract the disabled control per pixel to isolate
  diffuse indirect light. Disable reflections, AA, fog, glass and GTAO.
  Use the hardware ray-query path with 64 rays per anchor per batch, split
  across both hemispheres. Run the same number of frames as batches. A
  separate one-bounce solve at 64 batches isolates the first bounce. The
  GPU second-bounce number is the difference of the two solves.
* The [CPU estimator](../../../Packages/NGIN.Renderer.Interior/include/NGIN/Renderer/Interior/Reference.hpp)
  builds a median-split BVH over indexed opaque triangles. It traces
  cosine-weighted paths, checks every point and spot light against the
  triangles at each hit, and evaluates the configured radius, cone and
  range falloff. Analytic light sources account for fixture energy once.
  No area emission from the visible bulbs is added. Direct, first and
  second diffuse contributions are separate. A fourth RGB field records
  the first bounce with the GPU per-ray limit applied.
* Each CPU image averages two independently shifted Halton sequences of
  2,048 paths per pixel. The mean absolute half-difference was 0.00000271
  in the corner and 0.001680 in the lab. This indicates the scale of
  sampling noise. It cannot detect shared bias. No GPU probes, surface
  anchors, shadow maps or denoisers are inputs to the CPU result.
* This is a finite two-bounce diffuse reference. At the receiver the CPU
  uses the centre ray with 4 × 4 texture taps on that triangle, material
  occlusion and normal-incidence Fresnel. It omits normal maps, wetness
  and grazing-angle Fresnel. Secondary rays use interpolated normals,
  actual hit UVs and bilinear base-level colour. The GPU uses filtered
  primary textures and per-triangle secondary material samples. Shutter
  geometry, offsets, light visibility, ray distance limits and half-float
  rounding also differ. Expect some pixel-level disagreement.
* The strips use 1,400× gain on the corner and 1.7× on the lab, clamp to
  [0, 1], then apply a 1/2.2 display power. Metrics use the unmodified
  floating-point data before these display choices.

## Reproduce

From the repository root in a Windows developer shell with the native
CLI and staged [After Hours assets](../../../Examples/Engine.AfterHours/tools/README.md)
available, run the following. The offline executable uses the player's
asset directory directly, avoiding a second staged asset copy.

```powershell
$env:CC = 'clang-cl'
$env:CXX = 'clang-cl'
& build/dev/Tools/NGIN.CLI/ngin.exe stage --project Examples/Engine.AfterHours/AfterHours.Reference.nginproj --configuration Release --output build/m1011-reference
& build/m1011-reference/stage/bin/AfterHours.Reference.exe --verify
python Examples/Engine.AfterHours/tests/CompareReference.py
```

The [driver](../../../Examples/Engine.AfterHours/tests/CompareReference.py)
uses only the Python standard library. The default stage is
`build/players/Engine.AfterHours/stage`. Use `--stage` to override it.
Outputs go to `build/m1011-results/{corner,lab}`. Use `--report-only` to
read completed runs, or `--samples 64` for a quick noisy check.

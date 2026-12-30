# Surface GI follow-up · A steady camera

30 December 2026 · Windows · RTX 4080 · driver 617.42 · Release

## What changed when we opened Sponza in the editor?

The [previous review](m1010.md) put the same scene in Edit, Play and
the player. It missed a setting that mattered in the dark arcade.
The M8.11.5 Sponza launcher explicitly requested `--surface-filter stable`.
At `f2da7ed` the editor inherited **Original**. Both routes said **Surface**.
Replaying the filters at the same camera reproduced the difference.

We restored **Stable** for live Sponza and chapel Surface lighting.
The Lights panel now shows the filter, base rays, history and accumulation
policy. Preview the change, use **Apply to scene**, then save. **B** during
Play compares Original and Stable. Stopping Play restores the edit settings.

![Sponza at editor frame 48 with Stable, 4 rays, 96 frames and Live selected](gi-parity/sponza.png)

The selected settings in Sponza explain how the view was rendered. The
still cannot show flicker. The sequences below measure it.

## Is a quieter image more accurate?

We compared three runs in each of two dim areas of Sponza. Each D3D12
run held a 960 × 540 camera for 120 frames. We measured absolute changes
in 8-bit display luma over the last 56 frames. A separate 65-frame slide
travelled 35 cm and returned. The return column compares matched camera
positions. The last column compares the final held frame with a separate
`--gi reference` still. Lower values are better in all three columns.

| Crop and filter | Mean change per pixel | Mean return error | Mean reference error |
| --- | ---: | ---: | ---: |
| Arcade · Original | 0.01263 | 1.1800 | 2.9769 |
| Arcade · Stable + Live | 0.00659 | 0.7541 | 2.9814 |
| Arcade · Stable + Settle | 0.00297 | 0.7541 | 3.0283 |
| Gallery · Original | 0.00600 | 0.4667 | 1.5820 |
| Gallery · Stable + Live | 0.00322 | 0.2079 | 1.6130 |
| Gallery · Stable + Settle | 0.00104 | 0.2079 | 1.6321 |

Stable reduced mean frame changes in the arcade by 48% and return error
by 36%. Pixel changes of five or more levels fell from 45 to 20 there.
In the gallery that count went from one to three. Settle brought the
counts to six and zero. The [measurements](gi-parity/metrics.json)
include both crop rectangles, flags, sequence hashes and spatial errors.
The historical test key `surface` explicitly selects Original.

**Stable + Live stays the default.** Settle cut the remaining arcade
flicker by another 55% with the same return score. Its final image was
slightly farther from the reference in both crops. The reference itself
has visible sampling noise. These two views give us no reason to claim
that a longer hold recovers the missing detail in dark corners.

| Original, previous filter | Stable + Live, current default |
| --- | --- |
| ![Arcade with Original at frame 120](gi-parity/arcade-surface.png) | ![Arcade with Stable at frame 120](gi-parity/arcade-stable.png) |
| Stable + Settle | Independent reference still |
| ![Arcade with stationary averaging at frame 120](gi-parity/arcade-settle.png) | ![Arcade reference showing noise under the arches](gi-parity/arcade-reference.png) |

These are full player frames from the same build. Compare the masonry
under the two far arches and the wall above them. Even a very steady
screen estimate can miss a broad light gradient.

### What Settle accumulates

The patch solver keeps running. After eight unchanged updates the
[history pass](../../Packages/NGIN.Renderer.Terrain/shaders/RoomHistory.hlsli)
averages indirect light at matching architectural pixels. It checks depth
and normals. Once the history reaches its limit, each new observation
still gets weight `1 / history`. These observations already share patch
history, so a count of 96 does not imply 96 independent light paths.
Motion returns to ordinary reprojection. Relighting or a cut clears reuse.

The 192-frame arcade test measured mean changes in the final 48 frames
of 0.01043, 0.00610 and 0.00205 in [D3D12](gi-parity/stationary.json),
and 0.01029, 0.00585 and 0.00197 in [Vulkan](gi-parity/stationary-vulkan.json),
in the order above. In two separate indirect-only sequences we switched
emission and cut the camera halfway through. The first three frames
after each change matched Live byte for byte on both APIs.

A separate [one-bounce timing check](gi-parity/comparison.json) recorded
median GPU times of 0.458, 0.492 and 0.485 ms for the GI pass at 960 × 540.
This was one short run per mode on a shared machine, discarding the first
eight of 48 frames. It cannot establish a performance ranking or predict
the cost of the two-bounce scene.

## Why the choices differ

![Chapel at editor frame 48 with the patch filter and Hybrid available](gi-parity/chapel.png)

The chapel has the same patch controls and Hybrid. Its streamed terrain
does not provide the bounded architecture used by the cascade tests.

![After Hours at editor frame 64 with Surface atlas and eight batches and slices](gi-parity/after-hours.png)

After Hours normally opens with probes. We selected Surface in a temporary
copy to show the triangle atlas. It fills the room in one update and
then averages seven more batches at eight frames each. With unchanged
lights and geometry the configured work finishes after 57 updates.
Moving the camera leaves those samples intact. More batches provide more
directions. More slices spread the same work over more frames.

The [lighting package](../../Packages/NGIN.Renderer.Lighting/README.md)
now derives available methods from receiver data and owns the DDGI and
Split RC recorders. The neutral host runs them without a game. The
Terrain adapter still supplies the shader bundle. Interior needs compatible
receiver, traversal and shader bindings before it can expose those choices.

## Do the editor and player agree?

Holding the same live frame revealed another mismatch. Without a saved
profile, the `--scene` room path and editor chose different anti-aliasing.
Using spatial AA for both reduced mean absolute RGB error in the D3D12
Sponza viewport from 1.087 to 0.324 levels.

At frame 48 the default editor crop matched explicit Stable byte for byte
on each API. Against the player, mean absolute channel error was 0.3244
on D3D12 and 0.3266 on Vulkan. Fewer than 0.02% of channels differed by
more than four levels. A saved Original, 2-ray, 32-frame Settle profile
also passed. This pixel comparison covers Sponza. The live command tests
separately exercised the chapel, Basin and After Hours. The three editor
images above are D3D12 captures, saved as lossless PNGs.

### Reproduce on Windows

Use the [staged products](../guides/ngin-render-pipeline.md#verify-the-staged-windows-products)
and Python with NumPy. The two editor tests for scene changes use temporary
documents. The original Vulkan probe run hit an Overwolf loader error.
Setting `$env:DISABLE_OWE_VULKAN_LAYER='1'` in the test process let it pass
with validation still enabled.

```powershell
.\Tools\NGIN.Editor\Open-Editor.ps1 -Scene Sponza -Api d3d12 -LightsPanel -NoBuild
python Examples/Engine.Meadow/tests/Hybrid.py --out build/gi-review/measured --views arcade gallery --modes surface stable settle --hold 120 --warmup 64
python Examples/Engine.Meadow/tests/IndirectProfile.py --workloads comparison --modes surface stable settle --out build/gi-review/comparison.json
foreach ($api in 'd3d12','vulkan') {
    python Examples/Engine.Meadow/tests/SettledGI.py --api $api --out "build/gi-review/held-$api.json"
    python Examples/Engine.Meadow/tests/ProbeFields.py $api
    python Tools/NGIN.Editor/tests/SurfaceParity.py $api
    python Tools/NGIN.Editor/tests/Rendering.py $api
    python Tools/NGIN.Editor/tests/AfterHours.py $api
    & build/players/Renderer.Providers/stage/bin/Renderer.Providers.exe $api
}
```

The focused Scene.Cook, Scene.Documents and Lighting.Clusters tests also
passed. The next question is how much of the remaining error comes from
placing and interpolating patches versus sampling the light at each patch.

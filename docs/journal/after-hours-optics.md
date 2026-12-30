# After Hours · What the glass and the shadows gave away

30 December 2026 · [M10 review](m10.md) · [Player controls](../../Examples/Engine.AfterHours/README.md)

A player saw an enormous reflected sign as they approached the window, a cone
of light below a dark pendant, a blue beam that seemed to contain a second
cart, and a wall lamp that barely grounded the shelving. We revisited the
same subjects with fixed cameras in the staged Windows player. These are new
engine captures at 840 × 472 on an RTX 4080 using D3D12. The baseline was
`3aef019`. Measurements use linear HDR before exposure and bloom.

## Approaching the wet window

| Before | After |
| --- | --- |
| ![Old glass facing the neon sign](after-hours-optics/rain-before.png) | ![Wet glass showing the reflected repair sign and the exterior OPEN sign](after-hours-optics/rain-after.png) |
| ![Isolated lettering from 2.12 metres](after-hours-optics/pane0-before.png) | ![Corrected projection from 2.12 metres](after-hours-optics/pane0-after.png) |
| ![Oversized lettering from 44 cm](after-hours-optics/pane1-before.png) | ![Corrected projection from 44 cm](after-hours-optics/pane1-after.png) |

We isolated the two sign lights, disabled fog and diffuse GI, and moved
straight toward the pane. The cyan lettering went from **44 to 6,342 pixels**.
The mirrored camera was already in place. The glass shader applied an extra
perspective factor to its lookup and both panes reflected the room.

Sampling with the pixel centre and the internal viewport dimensions gives
**551 to 726 pixels** on the same move. The sign stays behind the glass at
a plausible distance. Reversed lettering is expected in a mirror. The inner
pane carries the wet, distorted reflection and both sheets attenuate light.
This remains a half-resolution, single-plane reflection. There is no
refraction or second internal reflection.

## Where the light starts and ends

| Before | After |
| --- | --- |
| ![Dark lens above the light cone](after-hours-optics/bulb-before.png) | ![Illuminated diffuser over the bench](after-hours-optics/bulb-after.png) |
| ![Bands near the inspection lamp](after-hours-optics/door-before.png) | ![Inspection lamp through the open shutter](after-hours-optics/door-after.png) |

The pendant's opaque diffuser hid its emissive filament. The pendant and
exterior wall fixture now give the cover a fraction of the filament emission
on the same circuit. The cone starts just below the pendant lens.

The old 12 fog samples stretched between the camera and the first visible
surface. A change in the surface behind the beam moved every sample in
front of it. We now integrate through each intersected light in 24 angular
intervals concentrated near the source. This fixes the sampling locations
relative to the light as the depth behind it changes. The shutter clips
both the light path and the camera ray. The 33+ light stress path uses
32 fixed distance steps through the light grid.

One attempt at depth-aware reconstruction left a dark line over the window.
All four low-resolution samples could disagree with the actual depth.
The composite now integrates the ray at full resolution in those gaps.
That costs more along thin edges. Objects behind translucent air should
remain visible. Their edges should no longer imprint a second pattern
throughout the light shaft.

**Motion check.** With only the pendant powered, we captured five 480 × 270
frames in 5 mm camera increments. In a 33 × 33 region below the diffuser,
the 99th percentile of absolute frame-to-frame red-channel change dropped
from **0.001941 to 0.000305** (84%). The final mean red value was 0.0216.
This measures one moving view. Fast sweeps and thin shadow edges can
still alias. No temporal history is used.

## The amber wall

| Before | After |
| --- | --- |
| ![Shelf and cabinet without cast shadows from the lamp](after-hours-optics/wall-before.png) | ![Shelf and cabinet shadows on the bricks](after-hours-optics/wall-after.png) |

The lamp already fed both GI providers. Turning off shadows with only that
lamp powered made **zero** difference. Light 7 had its shadow flag cleared.
We enabled its six shadow faces and set the mount against the wall. The
cabinet now casts a long shadow down the bricks. The fixture itself is still
excluded from the shadow map. The eight requested lights use 18 faces at
1024², increasing the default atlas from 48 to 72 MiB.

A small depth filter used to darken the combined image. The workshop now
shares [Meadow's GTAO shader](../../Packages/NGIN.Renderer.Lighting/shaders/InteriorOcclusion.hlsli).
It estimates occlusion from nearby geometry out to 22 cm, using a geometric
normal reconstructed from depth. Only diffuse bounce transmitted through
the glass is eligible. The screen-space correction fades with distance
and cannot see offscreen geometry. A separate RGBA16F target costs
28.1 MiB at 2560 × 1440 internal resolution, or 63.3 MiB at 150% per axis.
`--no-gtao` skips evaluation and retains the allocation.

With fog and reflections off and only the wall lamp on, the back of the
bin retained warm bounce in both modes. The values below are mean RGB
after subtracting the direct-only frame. Direct-only output was identical
with the GTAO flag on and off.

| Provider | Without GTAO | With GTAO | Mean bounce with GTAO |
| --- | --- | --- | --- |
| Irradiance probes | [View](after-hours-optics/probesNoAO.png) | [View](after-hours-optics/probes.png) | 0.00136, 0.000314, 0.000033 |
| Surface cache | [View](after-hours-optics/surfaceNoAO.png) | [View](after-hours-optics/surface.png) | 0.000618, 0.000110, 0.000027 |

## Reproduce the comparison

Use a staged [After Hours](../../Examples/Engine.AfterHours/README.md) player
and Python with NumPy. [TestOptics.py](../../Examples/Engine.AfterHours/tools/TestOptics.py)
keeps the original scene untouched. The optional capture directory saves
camera documents and display frames alongside the test run.

```powershell
python -B Examples/Engine.AfterHours/tools/TestOptics.py --backend d3d12 --captures build/optics/d3d12
python -B Examples/Engine.AfterHours/tools/TestOptics.py --backend vulkan --captures build/optics/vulkan
```

Both APIs passed the sign projection, window gap, circuit, motion,
shutter, wall shadow, warm bounce and contact checks with validation.
The closed shutter produced a black frame with the isolated inspection
lamp. The D3D12 lighting suite also passed with 32, 128 and 512 lights,
including the overlapping grid, alongside the weld and colour lab contact
checks. Meadow's D3D12 hardware contact test passed with the shared shader.
We restaged the player and editor preview. The image comparisons used the
player. GPU load varied on the shared workstation, so these captures
establish image behaviour only.

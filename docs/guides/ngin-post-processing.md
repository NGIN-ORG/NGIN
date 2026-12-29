# Scene exposure and colour

For a first comparison, open Sponza in the staged Windows player.

```powershell
$game = '.\build\players\Engine.Meadow\stage\bin\Engine.Meadow.exe'
& $game --d3d12 --demo sponza --shot arcade --tone agx --auto-exposure on --bloom .04
```

Turn towards the covered aisle. **F8** holds the exposure while the meter
continues to measure light. **F10** cycles through the histogram, false
colour, a calibration chart and the normal image. **F7** switches between
automatic and manual. **F6** cycles the five views at the same EV. These
shortcuts apply to interactive Meadow windows. They leave the scene file
alone. A change in midtone brightness when switching curves is expected.

## Author a scene

Run `pwsh -File Tools/NGIN.Editor/Open-Editor.ps1 -Scene Basin -Api d3d12`.
Choose **Post FX** above the viewport or **Window → Post processing**.
A slider shows a live preview and commits one undo step on release.
Escape cancels the drag. Right-click a slider to restore its default.
Expand **Metering and adaptation** with Auto selected. Save to persist the
grade. The three presets change the view and colour controls while keeping
the current exposure settings. Natural uses base AgX, Canopy adds contrast
and saturation, and Night uses ACES 2 with 5% bloom.

Meadow and Basin support live grading. Other 3D providers can author
settings even when their preview has no display transform. The editor
uses [the same commands as MCP](ngin-editor-commands.md#scene-post-processing).
Use [view.exposure](ngin-editor-automation.md#inspect-exposure) to check
capability. For an offscreen screenshot, add `--post-panel` to an editor
3D `--capture image.ppm` command with the staged Meadow preview library.

A scene may include this top-level field. An omitted or empty block
keeps Classic with manual exposure, no grading, bloom or vignette.
An explicit player switch overrides the corresponding authored field.

```json
{
  "postProcessing": {
    "tone": "agx", "automatic": true, "ev": 0.25,
    "minEV": -3, "maxEV": 2, "speedUp": 3, "speedDown": 1,
    "bloom": 0.04
  }
}
```

## Player options

These options work in Engine.Meadow and Engine.Quay. Use `--vulkan` or
`--d3d12`. Quay has no scene document. Without an exposure override it
retains the original walk and shot exposure. Selecting either value of
`--auto-exposure` replaces that positional response with a base of one,
or the supplied `--exposure`. Quay retains its original glare, falloff
and desaturation with Classic. The shared bloom and vignette each
replace the corresponding legacy effect when enabled.

| Switch | Behaviour |
| --- | --- |
| `--tone classic\|interior\|agx\|aces2\|neutral` | Legacy channel curve, lifted toe, base AgX, ACES 2.0 SDR or analytic Khronos PBR Neutral. |
| `--ev 0` | Compensation in stops, −4 to +4. Always applied after metering. |
| `--auto-exposure on\|off` | GPU histogram metering. Default off. |
| `--freeze-exposure on\|off` | Hold the current correction. Initial frames and camera cuts snap to target. |
| `--center-weighted on\|off` | Prefer the centre by default. Off gives all sampled areas equal weight. |
| `--low-percent 10 --high-percent 90` | Trim the darkest and brightest weighted tails. Leave at least one percentile. |
| `--min-ev -3 --max-ev 2` | Clamp the automatic correction. Equal limits lock it to that value. |
| `--speed-up 3 --speed-down 1 --deadband .1` | Stops per second entering bright and dark areas, then a tolerance in stops. |
| `--temperature 6500 --tint 0` | Approximate white balance in kelvin and green to magenta correction. |
| `--contrast 1 --saturation 1` | Contrast around 18% grey and saturation relative to Rec.709 luminance. |
| `--bloom 0 --vignette 0` | Mix in a five-scale scattering approximation and reduce brightness towards the corners. Range 0 to 1. |
| `--post-view scene\|histogram\|false-color\|calibration` | Temporary display inspection. Raw GI debug masks take priority. |

The histogram covers −12 to +12 stops relative to 18% grey. Dim bars are
trimmed samples. The amber line marks the target and cyan the applied
correction. Both show the source brightness that would land at middle
grey before compensation. A marker further left implies a larger correction.
False colour shows exposed brightness before grading. Purple is below −6,
blue below −3, cyan below −0.25, green within ±0.25, yellow below +2,
orange below +4 and red at or above +4 stops.

The calibration chart supplies 17 steps, −8 through +8 EV, in grey, green,
amber, blue and pink. Below are a continuous ramp, black and 18% grey.
The selected curve, EV, white balance, contrast and saturation still apply.
The chart bypasses the camera base, adaptation, bloom and vignette.
For a comparison matched at 18% grey, start at +0.587 EV for AgX, +1.360
for ACES 2 and +0.746 for Neutral against Classic at 0.

## Capture and verify

```powershell
& $game --demo sponza --shot arcade --tone agx --ev .587 --width 1280 --height 720 --capture build/grade.ppm --capture-hdr build/source.pfm
python -I Examples/Engine.Meadow/tests/PostProcessing.py d3d12
python -I Examples/Engine.Meadow/tests/PostProcessing.py vulkan
```

Stage both players before running the test. The PFM option is specific to
single Meadow stills. It saves RGB float32 in scene-linear Rec.709, after
the lighting and any history resolve, before the final spatial filter,
sun shafts, grading and display dither. Supersampling retains the internal
extent. Use the same lighting and camera to compare raw captures. Changing
the grade leaves this buffer alone. The presentation target remains 8-bit SDR.

Automatic metering uses a reduced sampling grid, 128 log-luminance bins,
fractional votes and percentile clipping. It runs before compensation and
has no CPU readback. A first frame, reset, large teleport, abrupt rotation
or explicit sequence cut resets adaptation. Sequence steps use 1/60 s,
film uses its requested rate and interactive views use elapsed time.
Adaptation slows near the target and stops within the deadband. A still
shows the settled target. Use a sequence to evaluate the transition.

# Reviewing Briar frames on Windows

Use one build, graphics API, driver, resolution and render path for each
review set. The player fixes the camera path, sun, wind, clock, projection
and temporal warmup for five shots. The forest generation seed and exposure
come from the normal game shaders and content. HUD, projectiles and transient
sprites are disabled. The authored scene, plants and lanterns still contribute.

| Shot | What to inspect |
| --- | --- |
| `bark` | Close tree trunk, texture filtering, surface shading and the shadow boundary |
| `backlight` | Maple leaves against the light, silhouettes, wind and color transmission |
| `stand` | Dense wilderness, fine vegetation, distant trunks and indirect light |
| `canopy` | Crown against sky, shrine silhouette and temporal edge stability |
| `vista` | Distant terrain, tree coverage, fog, horizon and missing cells |

## Capture a review set

Build the example from the repository root with a Windows development shell
configured for the [graphics toolchain](../../../docs/guides/ngin-graphics.md).

```powershell
cmake -S Examples/Engine.Forest -B build/briar-route-win -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build/briar-route-win --target Engine.Forest ForestCompare -j 4
$player = "build/briar-route-win/Engine.Forest.exe"
$compare = "build/briar-route-win/ForestCompare.exe"
$review = "build/m5/diagnostics/vulkan"
& $player --vulkan --indexed --width 1280 --height 720 --shadow-size 2048 --diagnostics "$review/capture-a"
& $player --vulkan --indexed --width 1280 --height 720 --shadow-size 2048 --diagnostics "$review/capture-b"
& $compare calibrate "$review/limits.txt" "$review/capture-a" "$review/capture-b"
```

For Direct3D 12, change both the output directory and API flag to
`d3d12` and `--d3d12`. Repeat separately for a different geometry path,
shadow resolution or Hi-Z configuration. A capture requires an empty
directory. Allow about 475 MiB per 1280 × 720 capture. The index
`capture.txt` is written last and records the actual graphics path,
dimensions and shot settings.

Each shot has eight discarded warmup frames and one second of motion at
24 frames per second. Inspect the clip in sequence at normal speed and
step through individual frames. Look for shimmer, ghosting, detached
shadows, light leaks and disappearing vegetation. A viewer with PPM
sequence support can open `frame-000.ppm` through `frame-023.ppm`.

| File in each shot | Interpretation |
| --- | --- |
| `frame-012.ppm` | Midpoint display frame, RGB8 after temporal resolve, bloom and tone mapping. All other frames use the same format. |
| `linear.pfm` | Midpoint scene-linear RGB after reflections and temporal resolve, before display conversion. The renderer stores FP16. The file expands each value to float32. |
| `depth.pfm` | Reversed raster depth from the winning fragment, float32. Near 0.1 m maps to 1, far 176 m and sky map to 0. |
| `motion.pfm` | Previous UV minus current UV in the first two channels, previous clip W in metres in the third. Motion includes camera jitter and vegetation movement. Sky is zero. |
| `objects.u64le` | One unsigned 64-bit little-endian scene object ID per pixel, top row first with no header or padding. Zero denotes sky. Procedural vegetation and terrain belong to the scene's woodland object. |

PFM files use standard bottom-to-top row order, a negative scale of −1
and little-endian float32 samples. PPM rows start at the top. The four
extra planes are synchronized with the midpoint frame and use its
jittered sample positions. Keep the matching scene document with the
review notes to resolve object IDs to names.

## Inspect a frame or find isolated changes

Open [Review.html](../tools/Review.html) from disk in Edge or Chrome.
It reads only the folders you select and works offline. The browser
may describe folder access as uploading files. The viewer sends no
requests and makes no changes to the captures.

1. Select **Open reference** and choose the directory containing
   `capture.txt`. Play each shot and step through its 24 frames with
   the left and right arrow keys. Use 1:1 zoom to check fine edges.
2. Select **Open candidate** and choose a second capture with matching
   settings. Switch to **Wipe** and drag the split to compare shading
   and silhouettes. A is on the left and B is on the right.
3. Use **Find peak in clip** on the Display layer. It scans all 24
   frames, including frame 12. The orange bars show each frame's
   largest channel difference relative to the strongest in the shot.
   The viewer jumps to that frame and marks the strongest pixel in white.
4. Choose **Zoom to peak** to center that pixel at 4×. Use `[` and `]`
   to cycle through changed pixels. The viewer rings individual changes
   in amber for up to 512 changed pixels. For large changes it samples
   the first 4,096 pixels plus the strongest and labels the selection
   as sampled. Counts and peak values always cover the entire image.
5. Select an auxiliary layer to inspect frame 12. HDR uses a tone-mapped
   preview, depth uses a log scale, motion maps horizontal and vertical
   offsets to red and green, and object IDs use false colors. Point to a
   pixel for the source values and largest absolute channel difference.
   Coordinates start at the upper left. ID differences are binary.

For the D3D12 repeatability run below, select `capture-a` and `capture-h`,
then **Vista**, **Find peak in clip** and **Zoom to peak**. The first
selected pixel shows the red channel changing from 93 to 112.

## Compare changes without replacing references

Calibration measures the maximum absolute difference, mean absolute
difference and changed scalar sample count for each shot and layer.
Object IDs use exact equality. Their mean difference is the fraction
of pixels whose owner changed. The display frame has its own limits.
The other 23 display frames form a single clip metric. Supply additional
independent repeat directories after `capture-b` to take the observed
maximum of each metric across repeats. No margin is added to these limits.

Generate a separate capture with the build under review. Use the same
command line and a fresh output directory.

```powershell
& $player --vulkan --indexed --width 1280 --height 720 --shadow-size 2048 --diagnostics "$review/capture-c"
& $compare check "$review/limits.txt" "$review/capture-a" "$review/capture-c"
```

The check reports measured and permitted values. Exit 0 means every
metric fits its measured envelope. Exit 1 signals a visual difference.
Exit 2 signals invalid input, changed reference bytes, incompatible capture
settings or an I/O failure. Profiles include a checksum of the reference
and must be created outside the capture directories at a new path.
Changing the reference requires a new calibration.

**Approval is a separate human decision.** A repeatable artifact can
still be a rendering bug. Review the reference images, motion and limits
before adopting them. Record technical results separately from art
direction approval. If an intentional change needs a new reference,
capture independent repeats in a new directory, inspect the differences,
record the decision and retain the prior reviewed set for comparison.
Neither command promotes a candidate or overwrites a profile.

## Windows repeatability observations

The initial M5 run on a Windows RTX 4080 with NVIDIA 617.42 used indexed
geometry at 1280 × 720, 2048-pixel shadows and the default Briar scene.
Validation was off for these captures. Each API had its own reference A.
The first profile used repeat B and was checked against C. A second
profile used B, D, E, F and G with H held out. C stayed out of that
calibration. Run both checks independently of any art approval.

| API | Check C with one repeat | Check H with five repeats | Changed display channels across the 120 frames for H |
| --- | ---: | ---: | ---: |
| Vulkan | 29 of 30 passed | 30 of 30 passed | 25 of 331,776,000 |
| D3D12 | 21 of 30 passed | 26 of 30 passed | 264 of 331,776,000 |

Depth and object ownership matched exactly on all five midpoint frames
for C and H on each API. The Vulkan C exception consisted of three
motion channels differing by at most 0.000000954. The D3D12 H exceptions
were the bark clip and the vista display, linear HDR and clip checks.
Only 13 pixels changed on the vista midpoint display. Ten were next to
a depth discontinuity above 3% in the surrounding 3 × 3 neighborhood.
The largest D3D12 H display difference was 19 channel levels at vista
frame 14, pixel (779, 471). The five-repeat limits remain unchanged.

The original camera pass used unordered atomic appends. An ordered
prefix sum now emits indexed and mesh commands in cluster order. A fresh
set of three captures per API under **the same 1280 × 720 settings**
matched exactly on all 30 comparisons, including the independent third
capture. The maximum, mean and changed counts were zero for both APIs.
This result uses the same rendering path in the player and diagnostics.
It does not establish a universal tolerance on other hardware.

Keep the failed comparisons for technical review. A passing repeat
check alone cannot establish that the canopy motion or silhouettes
meet the visual quality bar.

## Automated checks

```powershell
ctest --test-dir build/briar-route-win -R "^Forest\.(vulkan|d3d12)\.Diagnostics$" --output-on-failure
```

The Windows tests use odd-sized frames and a scene object ID above 32 bits.
They exercise indexed rendering on Vulkan and request mesh rendering with
Hi-Z on Direct3D 12. They verify the six comparison metrics, rejection of
overwrites, invalid plane sizes and changed reference bytes. Each test
works in a disposable directory and leaves its evidence on failure.

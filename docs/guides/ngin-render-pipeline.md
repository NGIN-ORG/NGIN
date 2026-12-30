# Configuring a 3D view

Use the same lighting options to compare Sponza, the woodland chapel,
Alder Basin, After Hours and its colour lab. The [M8.10 journal](../journal/m810.md)
shows matched frames and measured costs. See the [Meadow controls](../../Examples/Engine.Meadow/README.md)
and [After Hours controls](../../Examples/Engine.AfterHours/README.md) for the controls specific to each scene.

## Compare the same camera

In the Windows kit start **01** and press **P** to alternate surface and
probe lighting. **L** switches Sponza's four globes. Compare the floor,
the bases and the arch behind the blue lamp. In **10** press **P** again
to try the same change in After Hours. The title names the active method.
**13** and **14** isolate the sphere shadow from M8.9.2.

From the repository root with the Release products staged, use PowerShell.

```powershell
$meadow = 'build/players/Engine.Meadow/stage/bin/Engine.Meadow.exe'
$shop = 'build/players/Engine.AfterHours/stage/bin/Engine.AfterHours.exe'
& $meadow --d3d12 --demo sponza --shot emission --tone agx --local clustered --indirect probes --aa quality
& $meadow --vulkan --demo chapel --shot sanctuary --local clustered --indirect surface --aa spatial
& $meadow --d3d12 --world reach --shot bank --indirect probes --probe-rays 64 --aa spatial
& $shop --backend d3d12 --shot 0 --switch-gi --indirect probes --aa quality
& $shop --backend vulkan --lab --shot 600 --neutral-ball --indirect surface --gi reference --aa quality
```

## Independent controls

| Option | Selection | Cost and restrictions |
| --- | --- | --- |
| `--indirect` | `off`, `surface`, `probes` | Select diffuse bounce. Disabling it leaves direct light and independently enabled reflections. |
| `--local` | `off`, `clustered` | Clustered forward shading supports 512 point or spot lights. Meadow also accepts the existing four-source `traced` path. |
| `--shadow-budget` | 0 to 512 | Clustered local shadows. When oversubscribed, active lights take priority. Range, camera position, brightness and recent residency affect the ranking. Unselected lights still shade receivers. |
| `--shadow-policy` | `coverage`, `resolution` | Preserve as many shadowed lights as possible, or keep the requested size and prioritize the lights that fit. |
| `--shadow-size` | 512, 1024, 2048 | The 96 MiB cap may lower the actual resolution. Use `--fixed-shadows` to replace contact hardening with fixed PCF. |
| `--traversal` | `auto`, `compute`, `hardware` | Automatic chooses inline ray queries when available. Compute traverses a software BVH on the GPU. An explicit unsupported hardware request fails. |
| `--aa` | `off`, `spatial`, `quality`, `ssaa` | Native, edge filter, 150% and 200% per axis. The larger sizes shade about 2.25× and 4× the pixels. No temporal image history for AA. |
| `--no-reflections` | Flag | Disables optional reflection work. Direct material highlights remain. |

For the [Sponza hybrid experiment](../journal/m810-hybrid.md), start the
Meadow player with `--demo sponza --indirect hybrid --probe-density 2`.
Press **P** once for surface, twice for probes and **H** for hybrid at
the same position. Sponza and Chapel both expose hybrid in the editor. The
workshop and colour lab support surface cache and probes.

In Sponza and the three [test rooms](../journal/m811.md), press **C** or use
`--indirect ddgi --probe-budget 4096` to try the scrolling irradiance fields.
Press **P** to return to the surface cache. Use `--probe-room divider --door 1`
instead of a shot and press **O** to close the door or **L** to change emission.
Press **V** for one-bounce Split RC. Compare against `--indirect splitrc --split-merge off`
for the same rays or `--indirect surface --bounces 1` for the standard cache.
The viewer keeps the original bounce count when switching back. Both experiments
support `--traversal compute`. They are confined to Sponza and its test rooms.

For offscreen measurements `--sequence N --capture frames.ppm --gpu-timings --trace run`
writes `run.gpu.csv` with GPU timestamps per pass and frame. Sequence captures
include all frames, including startup. Keep the CSV separate from the capture.

The historical `--gi` flags have distinct meanings. On Meadow use
`--gi indirect` to see only diffuse bounce and `--gi direct` to compare with
direct light. Patch diagnostics require a live surface cache, including in hybrid
mode. Select surface alone for repair and reference.
On After Hours use `--gi cached` or `--gi reference` to select 64 or 512
directions. The latter is a high-sample real-time comparison. Use the
[offline diffuse reference](../plans/measurements/m1011-reference.md)
for independent error measurements and the [sampling study](../plans/measurements/m1011-sampling.md) for visibility tradeoffs. `--gi off` overrides the diffuse
selection in After Hours.

- **Meadow** keeps surface GI in its indoor demos and ambient sky for Basin
  until requested. The probe field fits the building. A second 8 m grid
  follows streamed terrain in whole cells. Thin partitions can leak light.
  Up to four point lights enter the bounce estimator. Spots and additional
  direct sources do not all contribute bounce. The clustered shadow atlas
  uses opaque casters including terrain and trunk proxies, excluding leaf
  cutouts and water. The sun retains its cascades.
- **After Hours** defaults to probes. Its surface variant builds a fixed
  set of patches from triangles. Use `--patch-size 0.12` with
  `--indirect surface` to set the spacing in metres. The range is 0.08–0.50.
  The workshop defaults to 0.16 and the lab to 0.08. The `--bounce` budget
  controls up to 512 local sources per cell. Light and moving-object changes
  can refresh the entire solution. `--switch-gi` prepares both providers
  and enables **P**. Omit it for a single provider.
  Use `--surface-batches 1` for the fixed estimate, or allow more
  angular samples over subsequent frames. `--surface-slices 8` spreads
  each additional batch across eight frames. `--surface-limit` caps
  each incoming RGB channel before accumulation. Higher limits can
  retain energy from bright paths at the cost of more visible outliers.
- **No ray geometry** in After Hours requires `--indirect off --no-reflections`.
  On Meadow use `--local clustered --indirect off` to retain sky fill and
  avoid ray-traced local shadows. Choosing compute still runs ray traversal
  when a feature requests it.

## Editor and persistence

Open **03** for Sponza, **07** for the chapel, **09** for Basin or **12**
for the workshop. **Window > Lights** opens the same controls. Switch
**Surface**, **Probes**, **Direct** and AA in the inspector. Use the
[command host](ngin-editor-automation.md#inspect-local-lights) to automate
the same choices. `view.indirect.hybrid` is available in Sponza and
the chapel. Sponza also offers `view.indirect.ddgi` and
`view.indirect.splitrc`. Unsupported commands expose a disabled reason.

Select **Surface** and expand the row below the methods. Its name identifies
where the view stores indirect light.

| View | Controls | What changes while you wait |
| --- | --- | --- |
| Sponza and chapel, **Surface patches** | Filter, base rays, history and accumulation. Defaults are **Stable**, **4 rays**, **96 frames**, **Live**. | Visible patches keep receiving samples. **Settle** also averages matching stationary pixels on architecture after eight unchanged updates. It resumes normal filtering when you move. |
| After Hours, **Surface atlas** | Batches and slices. The interactive defaults are **8 batches** and **8 slices**. | The first batch covers the room. Each later batch takes eight frames at this setting. Once the budget is met the atlas holds until invalidated. Camera motion alone preserves it. |

After Hours still opens on **Probes** unless the scene specifies another
method. Basin's outdoor Surface path has no architectural patch controls.
In Sponza and the chapel, **Spatial** filters indirect light and **Spatial AA**
filters final image edges. Authored rooms without a profile use spatial AA
in the editor and with `--scene`. The [comparison](../journal/gi-parity.md)
shows the effect of the two accumulation settings.

Changing a view leaves the document alone. Use **Apply to scene**
in the Lights panel or `scene.applyRendering` to store the selected indirect method,
its active [Surface settings](ngin-scene.md#optional-render-profile), AA
and local shadow settings in one undoable edit. Choose **More shadows**
for coverage or **Fixed size** for resolution, then pick the requested
face size. From automation, use `view.shadows` to inspect the preview,
`view.shadow.coverage` or `view.shadow.resolution` to select the policy,
`view.shadow.1024` to change size and `view.shadow.budget` with
`{"lights":32}` to cap the number of shadowed lights. `scene.resetRendering` removes the saved
override. Save the document for the player to pick up the profile.
Explicit `--indirect`, `--aa`, `--shadow-policy`, `--shadow-size` and
`--shadow-budget` arguments override individual fields.
Use `--surface-filter`, `--rays`, `--history` and `--surface-accumulation`
for patches or `--surface-batches` and `--surface-slices` for the atlas.
Direct-only inspection stays local to the viewport. The scene selector
chooses a known variant inside a trusted module.

Save a light edit in **03** and run **04** to see it in the player.
**01** and **02** retain the repeatable four-globe test. They use
`--demo sponza`. The two editable lamps are part of the authored scene
loaded with `--scene`. Use one of those two entry points at a time.

```powershell
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Sponza -Api d3d12 -LightsPanel
./Tools/NGIN.Editor/Open-Editor.ps1 -Scene Chapel -Api vulkan -LightsPanel
& $meadow --d3d12 --scene Examples/Engine.Meadow/content/sponza.scene.json --aa quality
```

Rebuild the editor and provider together for private preview ABI 16.
On first use let the script refresh the project snapshot so it includes
the new staged scene files. Afterwards `-NoBuild` reuses it.

## Ownership and extension points

For an example that links both shader bundles and selects a renderer
without any game code, see [Renderer.Providers](../../Examples/Renderer.Providers/README.md).
The [progressive GI comparison](../plans/measurements/m1011-reference.md)
and [shadow budgets](../plans/measurements/m1011-shadows.md) include controls
for reproducing the M10.11 tests.

[ViewPipeline.hpp](../../Packages/NGIN.Renderer.Lighting/include/NGIN/Renderer/ViewPipeline.hpp)
holds per-view policy and size calculation. The optional
[lighting package](../../Packages/NGIN.Renderer.Lighting/README.md) owns
cluster masks, local shadow caching, light evaluation, ray intersection
helpers, probe integration and lookup, surface receiver weights, planar
reflection recording, Fresnel helpers and sorted transparency.
[Display processing](ngin-post-processing.md) supplies exposure, bloom,
colour transforms and spatial AA. A 2D product can continue to omit those
3D services.

The [Terrain renderer](../../Packages/NGIN.Renderer.Terrain/src/Renderer.cpp) schedules
streaming, terrain, wind, sun, water and its screen-driven surface cache.
The [Interior renderer](../../Packages/NGIN.Renderer.Interior/src/Renderer.cpp)
schedules room geometry, motion, its [surface atlas](../../Packages/NGIN.Renderer.Lighting/SurfacePatches.md),
glossy captures, rain glass and local fog. These two frame loops still
own different geometry, materials and descriptor layouts. Each adapts its
geometry to the same lighting routines. Both consume the shared planar
reflection recorder. After Hours also uses sorted glass. A new scene
needs to supply its material inputs, occluders, dirty regions and light
sources. A component with no consumers can remain unallocated.

## Verify the staged Windows products

```powershell
foreach ($api in 'd3d12','vulkan') {
    python -I Examples/Engine.Meadow/tests/Clustered.py $api
    python -I Examples/Engine.Meadow/tests/ProbeFields.py $api
    python -I Tools/NGIN.Editor/tests/Rendering.py $api
    python -I Tools/NGIN.Editor/tests/SurfaceParity.py $api
    python -I Tools/NGIN.Editor/tests/AfterHours.py $api
    python Examples/Engine.AfterHours/tools/TestLighting.py --backend $api --stress --report "build/lighting-$api.json"
}
python -I Examples/Engine.Meadow/tests/Parity.py
python -I Tools/NGIN.Editor/ReviewRendering.py --out build/my-review
```

[SurfaceParity.py](../../Tools/NGIN.Editor/tests/SurfaceParity.py) compares
the editor's live viewport with a player sequence at frame 48. For custom
offscreen captures add `--capture-frame N` (1–256) to the editor capture
command with a live preview provider. The editor repeats the held camera
and prints the viewport rectangle. A single Meadow still uses a different
sampling budget.

The workshop lighting suite needs NumPy. The kit builder uses Python 3.11+
and expects the two staged players, both matching preview modules, the full
asset cooks and the staged editor. It checks matching preview content and
the ZIP CRCs. It refuses to overwrite an existing review.

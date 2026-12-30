# M10.10 and M10.11 · One project in the editor and player

A scene should be editable, playable with F5 and runnable outside the editor.
A designer should be able to select a rendering technique from another project
without linking that project's executable or preview. Keep the editor optional.

## Sequence and acceptance

| Step | Change | Evidence required |
| --- | --- | --- |
| 10.10.0 | Trace ownership of each renderer, input loop, asset and scene | Document gaps and establish controls in the [journal](../journal/m1010.md). |
| 10.10.1 | Register providers with capabilities, requirements and explicit errors | A neutral client selects providers, including an independently registered one. Reject duplicates and unsupported combinations. |
| 10.10.2 | Move GPU implementations into optional packages | Link multiple shader bundles without name collisions. Supply content from the host. No include back into Examples. |
| 10.10.3 | Share simulation and controls across edit, play and standalone | Play from edits, pause, step and stop. Check that the edit state survives. |
| 10.10.4 | Migrate scenes and effect routes | Check Alder Reach, Basin, Mere, Briar, Sponza, Chapel, After Hours, bleed lab, effects, workbench and Rowan. Audit older players separately. |
| 10.10.5 | Make settings and verification repeatable | Change a supported setting, save, reopen, compare player. A generic movement fallback cannot count as a project Play test. |
| 10.11 GI | Accumulate fresh samples, invalidate on lighting and geometry changes, compare to an independent reference | Compare stationary dark detail, camera movement, changed lights and a reset. Report any remaining bias. |
| 10.11 lights | Remove the eight-shadow limit, bound memory, expose residency and cache misses | Exercise point and spot lights, oversubscription, moving casters and cached frames. Check CPU indices against GPU lookup. |
| 10.11 experiments | Evaluate additional sampling and shadow strategies as opt-in alternatives | Compare against the deterministic control. Require measured image and cost evidence before changing defaults. |

## Research decisions

- [Unity's pipeline selection](https://docs.unity3d.com/6000.1/Documentation/Manual/srp-setting-render-pipeline-asset.html)
  separates implementation and quality configuration. Keep NGIN's packages optional.
  Select a compatible implementation first, then configure each view.
- [Godot's renderer comparison](https://docs.godotengine.org/en/latest/tutorials/rendering/renderers.html)
  illustrates why a fallback can change a scene. Report unsupported forced requests.
  Distinguish automatic traversal selection from an explicit hardware request.
- [Epic's virtual shadow map analysis](https://dev.epicgames.com/documentation/unreal-engine/virtual-shadow-maps-in-unreal-engine?application_version=5.9)
  highlights invalidation cost. Start with cached faces, resolution and residency
  budgets. Count redraws separately from resident lights. Whole-face caching
  and virtual page allocation are different techniques.
- [DDGI](https://research.nvidia.com/publication/2019-05_dynamic-diffuse-global-illumination-ray-traced-irradiance-fields)
  provides a probe comparison. Separate sampling variance from patch interpolation
  bias. A stationary surface estimate can be repeatable and still wrong.
- [ReSTIR DI](https://research.nvidia.com/publication/2020-07_spatiotemporal-reservoir-resampling-real-time-ray-tracing-dynamic-direct)
  trades exhaustive evaluation for sampled candidates and reuse. Keep clustered
  lighting as a control. Sampling direct light cannot establish indirect convergence.

Rendering algorithms belong in engine libraries. Scene layouts, placement rules,
actions and seeds belong in game code or documents. Editor adapters may own view
lifetime and input mapping. Keep device resources, render passes and shading out
of those adapters. A shader package alone does not meet the criterion.

## Review outcome

[The journal](../journal/m1010.md) contains editor captures, test scope and
the conclusions from the transport experiments. The
[launcher table](../../Tools/NGIN.Editor/README.md#launch-a-demo) lists the
scene names. Keep the two decisions below separate when adding a game.

1. The developer chooses engine packages and supplies the compatible scene
   inputs. The [neutral host](../../Examples/Renderer.Providers/README.md)
   selects Interior, Terrain or an application factory for the same static
   triangle input. The [view guide](../guides/ngin-render-pipeline.md)
   describes richer inputs. No example executable is a dependency of a package.
2. Within a compatible view the designer can compare techniques and save
   a [render profile](../guides/ngin-scene.md#optional-render-profile).
   The trusted module binds project content and Play to the appropriate
   engine APIs. A document cannot load arbitrary native code or convert
   a game's custom materials and simulation to a different format.

| Product | Optional renderer | What stays with the project |
| --- | --- | --- |
| [After Hours](../../Examples/Engine.AfterHours/README.md) | [Interior](../../Packages/NGIN.Renderer.Interior/) | Workshop, inspection lab, cart and shutter, bench effects |
| [Meadow](../../Examples/Engine.Meadow/README.md) | [Terrain](../../Packages/NGIN.Renderer.Terrain/) | World recipe, tile producer, Sponza groups, chapel layout and game |
| [Forest](../../Examples/Engine.Forest/README.md) | [Woodland](../../Packages/NGIN.Renderer.Woodland/) | Trees, route, ambience, voxel game |
| [Effects Lab](../../Examples/Engine.EffectsLab/README.md) | [EffectStage](../../Packages/NGIN.Renderer.EffectStage/) | Six effect scenes and their triggers |
| [Pier 07](../../Examples/Engine.Quay/README.md) | [Waterfront](../../Packages/NGIN.Renderer.Waterfront/) | Pier layout, door and walking controls |
| [Mosslight Island](../../Examples/Engine.Mixed/README.md) | [Comparison](../../Packages/NGIN.Renderer.Comparison/) | Island layout and interactive comparison |
| [Mosslight](../../Examples/Engine.Woodland/README.md) | [Canvas](../../Packages/NGIN.Renderer.Canvas/) | Orthographic tile map and platform game |
| [Porto Lume](../../Examples/Graphics.Harbor/README.md) | [Harbor](../../Packages/NGIN.Renderer.Harbor/) | Village and boat recipes, material streaming and camera rail |

The generic Engine.Scene documents retain their existing 2D and 3D
pipelines. Command-line replays, cookers, test fixtures and Hello.Graphics
backend conformance checks are outside the playable scene list.

### Decisions after measurement

- Keep the Interior surface refinement enabled when that method is selected.
  Keep probes as the workshop default. Compare [clipping and residual
  bias](measurements/m1011-reference.md) before increasing the default limit.
- Keep the per-hit [reservoir experiment](measurements/m1011-sampling.md)
  optional. It can reduce visibility work in the overlap case. We have
  insufficient data to select it automatically or justify temporal reuse.
- Keep coverage as the default [shadow policy](measurements/m1011-shadows.md).
  Use fixed resolution for scenes that depend on fine blockers near the eye.
  Measure motion and cache invalidation before investing in virtual pages.
- A project can opt into [world-light selection](../../Packages/NGIN.Renderer.Lighting/LightStream.md).
  A single scene document and active view still support 512 lights each.
  Streaming cells, rebuilding the index and selecting per camera are explicit
  application responsibilities. Automatic authoring across many cells,
  virtual shadow maps and full spatiotemporal ReSTIR DI remain open work.

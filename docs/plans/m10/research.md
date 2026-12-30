# Which ideas should survive a production test?

30 December 2026 · [Current NGIN evidence](evidence.md) · [Effects goals](../ngin-authoring.md#particle-and-effects-editor)

We compared documented editor and runtime behaviour. We did not benchmark
competing products. The design choices and risks below are our inferences.
An algorithm reference does not imply a dependency or a licence decision.

## Give the artist one effect

**Niagara.** Selecting an emitter on the timeline brings up its module
stack. Epic also documents CPU costs for system and emitter scripts when
particles run on the GPU. Its lightweight emitters reduce work by restricting
what can run every tick. [Editor reference](https://dev.epicgames.com/documentation/en-us/unreal-engine/editor-ui-reference-for-niagara-effects-in-unreal-engine),
[scalability guidance](https://dev.epicgames.com/documentation/unreal-engine/scalability-and-best-practices-for-niagara), [lightweight emitters](https://dev.epicgames.com/documentation/unreal-engine/niagara-lightweight-emitters-overview?lang=en-US).

**Decision.** Make the timeline the place to select, retime and isolate an
emitter. Show one stack at a time. Let an output reuse an existing stream.
Recognise simple ballistic motion during cooking and compare evaluation
from birth records against stored state. Moving colliders or history-dependent
forces require state. Test one large emitter and many tiny instances at
equal visible count before promising that a GPU switch solves the problem.

**Unity Visual Effect Graph.** Contexts define processing stages and blocks
execute in order. Initialization associates capacity with allocation and
offers manual and recorded bounds. [Contexts](https://docs.unity3d.com/Packages/com.unity.visualeffectgraph@17.0/manual/Contexts.html),
[blocks](https://docs.unity3d.com/Packages/com.unity.visualeffectgraph@17.0/manual/Blocks.html),
[initialization](https://docs.unity3d.com/Packages/com.unity.visualeffectgraph@17.0/manual/Context-Initialize.html).

**Decision.** Preserve ordering within a stage. Open a small typed graph for
a single derived value, such as a fade driven by age. A user should never
have to rearrange nodes just to lower rain density. A recorded bound is a
sample, so include wind extremes, renderer width and parent motion. Flag
escaped particles and offer a deliberate expansion.

**Houdini.** Its particle solver controls minimum and maximum substeps and
can adapt to the distance travelled per step. [POP Solver](https://www.sidefx.com/docs/houdini/nodes/dop/popsolver.html).

**Decision.** Start with one fixed step. Test a fast spark crossing a thin
plate. Compare a swept intersection with two and four substeps. Limit
substeps, record saturation and show the reason for a missed hit. Avoid
a scene-wide simulation rate change to rescue one fast emitter.

**Godot.** The amount and emission ratio controls have different effects.
Lowering the ratio keeps the allocation and processing associated with the
configured amount. [GPUParticles3D](https://docs.godotengine.org/en/stable/classes/class_gpuparticles3d.html).

**Decision.** Separate artistic rate from reserved slots, active count,
rejected births and drawn particles. Hide memory estimates until the
layout is known. The [pressure run](evidence.md#189-alive-can-hide-228-missed-births)
shows how a nearly full emitter can silently lose hundreds of births.

**Blender Geometry Nodes.** An explicit simulation zone delimits state.
Caching supports revisiting frames and baking makes playback portable.
[Simulation zones](https://docs.blender.org/manual/en/4.4/modeling/geometry_nodes/simulation/simulation_zone.html).

**Decision.** State may cross a tick only through an explicit state or
event boundary. Reject same-step feedback loops. An upstream change
invalidates downstream checkpoints. A display-only edit should preserve
rewind. Test the same scrub path in two views sharing a document.

**EmberGen.** A VDB export samples the volume-processing stage, before
the later shading and lighting work. The timeline displays the export
range. [Export guide](https://docs.jangafx.com/embergen/pages/references/How-To%20Guides/exportVDB.html).

**Decision.** Distinguish a baked density field from a lit flipbook.
Show which channels are stored, the playback interval and whether scene
lights can affect the result. A striking preview alone cannot certify
an exported effect. Compare the cooked result under a second light rig.

## Compare algorithms by the failure they address

### Compute, sorting and overdraw

The GPUOpen sample demonstrates depth-buffer collision and sorting
billboards on the GPU. The FidelityFX radix implementation illustrates the
cost of eight four-bit passes for a complete 32-bit key. These are useful
algorithm references even when implementing against our graphics abstraction.
[GPU particles](https://gpuopen.com/learn/gpuparticles11-directx-11-sdk-sample/), [parallel sort](https://gpuopen.com/manuals/fidelityfx_sdk/techniques/parallel-sort/).

Trial compacted alive indices, bounded emission and GPU-written draw counts.
Sort indices per view only for outputs that need it. Keep the simulation
shared between cameras. Compare no sort, coarse depth bins and a full
stable reference. Count scratch bytes and timing of the sort separately.
The stress case is two interpenetrating plumes panning past a lit window.

Low-frequency smoke can be shaded at lower resolution. Depth reduction and
upsampling determine whether it leaks across a foreground edge.
[GPU Gems, off-screen particles](https://developer.nvidia.com/gpugems/gpugems3/part-iv-image-effects/chapter-23-high-speed-screen-particles).

Test a half-width, half-height smoke buffer against thin railings and dark
silhouettes. Use linear view depth with an explicit convention. Record
near and far depth in mixed cells and evaluate a full-resolution edge pass.
Reject a blurry halo even if the reduced target saves time. Sparks and
ribbon edges stay at native resolution in this comparison.

### Transparency and motion

| Candidate | Why test it | Likely failure and decision rule |
| --- | --- | --- |
| Sorted premultiplied sprites | Small implementation step from After Hours. Stable depth ties can use birth IDs. | A whole plume cannot cross one pane correctly. Split it at the pane in the reference. Keep sorted alpha for ordinary separated sprites. |
| Emissive contribution | Sparks need high HDR radiance with little extinction. With the existing premultiplied factors, zero source alpha plus emitted RGB can add light. | Check destination alpha, glass attenuation, bloom and resolve. Interleave emissive and absorbing layers in depth order. An additive pass on top of all smoke is incorrect. |
| Weighted blended transparency | A bounded, order-independent approximation for dense overlapping coverage. [McGuire and Bavoil](https://jcgt.org/published/0002/02/09/). | Weights can mix foreground and background colours. Compare red smoke against a cool lamp and an opaque foreground. Account for extra target bandwidth and the graphics blend-state gap. |
| Layered weighted blending | Separate depth layers reduce mixing between distant fragments. [Graphics Interface paper](https://graphicsinterface.org/proceedings/gi2021/gi2021-22/). | More storage and layer transitions. Move two plumes through a split. Reject visible bands, popping or a cost greater than the sorted solution at equivalent quality. |

Use an offline per-pixel sorted fragment reference for small deterministic
crops. First test one stationary frame and forward and reverse sweeps with
history disabled. Then compare coverage, brightness and trailing edges with
the intended AA path. A previous frame cannot reconstruct missing depth
order. Keep stochastic transparency outside the first baseline given the
project's sensitivity to noise and ghosting.

### Volumes

A sparse simulated grid and a streamed sequence solve different problems.
NVIDIA Flow describes an evolving sparse combustion simulation. Unreal's
sparse volume textures store volumetric data for playback and support
streaming, while a heterogeneous volume renders a material sampling that
data. [Flow](https://docs.omniverse.nvidia.com/kit/docs/flow/latest/overview.html),
[sparse volume textures](https://dev.epicgames.com/documentation/en-us/unreal-engine/sparse-volume-textures-in-unreal-engine),
[volume rendering](https://dev.epicgames.com/documentation/unreal-engine/heterogeneous-volumes-in-unreal-engine?application_version=5.9).

Test in increasing order of cost.

1. For a distant fire, use a flipbook with a fixed memory ceiling. Scrub
   across atlas frames and view from above. Watch for flat silhouettes.
2. For local mist, inject bounded density into an existing compatible fog
   grid if available. Compare against intersecting soft sprites and test
   double extinction. A game with no fog service must have a cheaper path.
3. For a close explosion, compare a short precomputed sparse sequence with
   the same camera orbit. Record active bricks, peak residency, decode
   bandwidth, missed frames, light response and the fallback during a seek.
4. Only prototype a live sparse solver if changing wind, obstacles or
   interaction materially alter the brief. Require a moving-obstacle test
   that the cheaper paths cannot pass. Define a brick pool and overflow
   policy before any allocation. Keep DCC readers out of the player.

For scale, one dense 256³ R16 scalar field would be 32 MiB before velocity,
lighting, padding, history or mipmaps. At 24 unique frames/s, uncompressed
playback would read 768 MiB/s. Those figures are arithmetic examples.
The current [format list](../../../Packages/NGIN.Graphics/include/NGIN/Graphics/Types.hpp#L37)
does not expose that scalar storage format. Measure a real asset and the
target format before adopting any provider.

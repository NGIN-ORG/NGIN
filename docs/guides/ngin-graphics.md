# Native graphics on Windows and Linux

`NGIN.Graphics` is an experimental C++23 rendering hardware interface.
The application selects a native device and controls submission, presentation
and frame pacing. It can use the interface alone or let `NGIN.RenderGraph`
plan a frame. No SDL or NVRHI runtime is involved.

Start with [Hello.Graphics](../../Examples/Hello.Graphics/README.md) for
focused rendering checks. Run [Porto Lume](../../Examples/Graphics.Harbor/README.md)
to explore an interactive scene with animated lighting, shadows, water
reflections and streamed materials. The
[architecture proposal](../plans/ngin-graphics-proposal.md) describes the
longer-term engine requirements. The implementation below covers a first
set of native workloads. See the [Windows hardware baseline](../plans/measurements/briar-win-4080.md)
for the tested configurations.

## Choose packages

Declare each dependency under `Uses` at version `0.1`. The
[example manifest](../../Examples/Hello.Graphics/Hello.Graphics.nginproj)
selects the D3D12 provider only on Windows and invokes the shader generator
through the existing project model.

| Package | Responsibility |
| --- | --- |
| [NGIN.Graphics](../../Packages/NGIN.Graphics/include/NGIN/Graphics/Graphics.hpp) | Public device, typed handles, recorders, queues, swapchains and errors. Only requires the C++ standard library. |
| [NGIN.Graphics.Backend.OpenGL](../../Packages/NGIN.Graphics.Backend.OpenGL/) | OpenGL 4.6 core, GLX and XCB. Supports WSLg through Mesa D3D12. |
| [NGIN.Graphics.Backend.Vulkan](../../Packages/NGIN.Graphics.Backend.Vulkan/) | Vulkan 1.3, synchronization2, timeline semaphores, dynamic rendering and Win32, XCB or Wayland surfaces. |
| [NGIN.Graphics.Backend.D3D12](../../Packages/NGIN.Graphics.Backend.D3D12/) | Direct3D 12, enhanced barriers, direct queues with independent fences, DXGI flip presentation and DRED diagnostics. |
| [NGIN.RenderGraph](../../Packages/NGIN.RenderGraph/README.md) | Pass liveness, dependencies, temporary buffers and textures, copy ranges, access transitions and recording on caller-selected workers. |
| [NGIN.ShaderCompiler](../../Packages/NGIN.ShaderCompiler/) | Offline HLSL compilation through DXC, reflected descriptor layouts and embedded SPIR-V, DXIL or optional GLSL 4.60. |
| [NGIN.UI.Renderer.Graphics](../../Packages/NGIN.UI.Renderer.Graphics/) | UI draw packets, textures and glyph coverage recorded onto an engine-owned target. The host retains the window and presents once. |

Include `<NGIN/Graphics/Graphics.hpp>` and the selected provider header,
such as `<NGIN/Graphics/Backend/OpenGL.hpp>`. Call `OpenGL::CreateDevice(desc)`,
`Vulkan::CreateDevice(desc)` or `D3D12::CreateDevice(desc)` in
`NGIN::Graphics`. Operations return
`Result<T>`, an expected value or an error with a code, message and native
status. Software devices, validation and presentation are independent opt-ins.
Check `Info()` for the adapter, driver string when available, queue mapping and descriptor limits. Query
`Budget()` only when its result reports `available`.

The [Briar player](../../Examples/Engine.Forest/README.md#check-the-renderer-in-wsl)
demonstrates WSL hardware selection. Its Linux manifest includes the OpenGL
provider and asks ShaderCompiler for GLSL variants. With this provider,
recorders can run on workers. Keep submission, device calls, swapchains and
final releases on the GL thread. All three roles share one ordered queue.
Review the [OpenGL binding limits](../../Packages/NGIN.Graphics.Backend.OpenGL/README.md)
before porting shaders that use system values for counted indirect draws.

## Device inventory

`Device::Info()` describes the selected adapter and provider limits.
`vendorId` and `deviceId` are native identifiers where reported. Zero
denotes missing IDs, dimensions or timestamp data. Texture creation rejects
dimensions above `maxTextureWidth` or `maxTextureHeight` before allocation.
An individual format can have tighter constraints. The sampled-texture
count is a provider limit per layout. Budget and usage are point-in-time
estimates and can change between calls.

`nativeMeshShader` and `nativeTaskShader` are optional booleans. Neither
flag authorizes recording mesh commands. D3D12 reports the combined
[mesh and amplification tier](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_d3d12_options7).
Vulkan queries mesh and task support independently and enables available
stages when the adapter supports mesh shaders. OpenGL leaves both unknown.
[Vulkan mesh shader features](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceMeshShaderFeaturesEXT.html).

`nativeRayQuery` reports the DXR 1.1 tier or support for Vulkan ray queries
and acceleration structures. Check `rayQueries` for usable
[inline triangle queries](#trace-opaque-triangles). D3D12 also checks
Shader Model 6.5. Vulkan enables the required features, device address
allocations and extension entry points on eligible adapters.
[Vulkan ray query requirements](https://docs.vulkan.org/refpages/latest/refpages/source/VK_KHR_ray_query.html)
and [DirectX Raytracing specification](https://microsoft.github.io/DirectX-Specs/d3d/Raytracing.html).

`graphicsTimestampPeriodNs` and `graphicsTimestampValidBits` describe the
graphics queue counter, using [D3D12 frequency](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12commandqueue-gettimestampfrequency)
or [Vulkan queue properties](https://docs.vulkan.org/spec/latest/chapters/queries.html).
They give no GPU durations on their own. [Briar's trace](../../Examples/Engine.Forest/README.md#compare-frame-delivery)
measures the host side of presentation.

## Dispatch a GPU-generated compute grid

Write one `DispatchArguments` record per grid, using three unsigned 32-bit
group counts in X, Y, Z order. Transition the device buffer from
`Access::ComputeWrite` to `Access::IndirectRead`, bind the consumer compute
pipeline and call `cmd.DispatchIndirect(buffer, byteOffset)`. The offset
defaults to zero and must be a multiple of four. The recorder verifies
that all 12 bytes fit. The producer owns the counts and must bound them
to at most 65,535 groups per axis and to the capacity of its outputs.
The CPU never reads the record to validate its values.

Declare the whole argument buffer for indirect access in the render graph.
The byte offset chooses one grid at execution time. Each grid starts its
group IDs at zero. Use separate passes for dependent writes and preserve
the previous contents of a read-modify-write output. The
[transient buffer example](../../Examples/Hello.Graphics/src/Transients.cpp)
generates two grids on the graphics queue and consumes them on the compute
queue. The providers use [Vulkan indirect dispatch](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDispatchIndirect.html),
[D3D12 ExecuteIndirect](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-executeindirect)
or the [OpenGL dispatch indirect buffer](https://registry.khronos.org/OpenGL/specs/gl/glspec46.core.pdf#page=387).

## Choose a geometry path

Use `DeviceInfo::meshShaders` for usable native mesh support and
`taskShaders` for optional task amplification. Keep an indexed variant for
unsupported devices and as a baseline on capable ones. Check `meshLimits`
and `taskLimits` for each stage's per-axis and total dispatch counts, local
sizes and invocation count. Budget outputs against `maxMeshVertices`,
`maxMeshPrimitives` and `maxTaskPayloadBytes`. Shader attributes and shared
memory can impose tighter combined limits. [Vulkan mesh properties](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceMeshShaderPropertiesEXT.html)
and [D3D12 mesh shader specification](https://microsoft.github.io/DirectX-Specs/d3d/MeshShader.html).

Select `PipelineDesc::mesh` in place of `vertex` and optionally supply
`task`. Keep the same fragment material and attachment layout. In either
path, pre-raster structured buffers use `Access::VertexRead`. A triangle
index buffer can transition from `IndexRead` for indexed drawing to
`VertexRead` when read as local meshlet data. Inside a rendering scope,
bind the pipeline and call `DispatchMesh(x, y, z)` for a nonempty grid or
`DispatchMeshIndirectCount(args, count, capacity)` for GPU-driven work.

Both indirect buffers start at byte zero in `IndirectRead` access. The count
is a 32-bit draw count. Each 12-byte `DispatchMeshArguments` record contains
three unsigned group counts. A task shader, when present, receives that grid
and emits its own mesh groups. Bound the GPU producer by the dispatch limits
and the allocated capacity. Recording validates the buffer sizes and direct
dispatch dimensions. A separate indirect command restarts the group IDs.
The [meshlet check](../../Examples/Hello.Graphics/src/Meshlets.cpp) uses one
counted grid over the compacted list. [Vulkan counted mesh commands](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDrawMeshTasksIndirectCountEXT.html).

## Share texture storage

`device.CreateTextureSet(base, mips, layers)` creates a collection of 2D
views. Index it by `mip + layer * mips`. A mip halves each dimension,
rounding down and clamping at one. Use `DeviceInfo::maxTextureLayers` and
the base extent to check the requested shape. Each handle exposes one
layer and level, including for D32 targets. Destroy each independently.
Outstanding recordings and submissions pin the storage they reference.

Vulkan and OpenGL share array storage across views. D3D12 places a 2D
mip chain per layer in a single heap to keep the shader binding as
`Texture2D`. Vulkan barriers use a single layer and mip. [Vulkan image
ranges](https://docs.vulkan.org/refpages/latest/refpages/source/VkImageSubresourceRange.html)
and [D3D12 subresources](https://learn.microsoft.com/en-us/windows/win32/direct3d12/subresources).

Import each handle into a graph with its own access and ready point.
Disjoint views can progress independently. Access tracking within a view
covers the whole view, including when a copy affects only part of it.
For example, `cmd.CopyTexture(view, upload, 256, true, Rect{4, 3, 5, 4}, 512)`
uploads a 5 × 4 region from byte offset 512 with 256 bytes per row.
The offset must be a multiple of 512, the pitch a multiple of 256 and the
buffer large enough for every padded row. Mark a partial graph write as
preserving previous contents where needed. Depth views support attachments
and sampling. [Hello.Graphics](../../Examples/Hello.Graphics/src/Depth.cpp)
checks sibling views, padded rows and unchanged pixels around a patch.

### Stream a window of material textures

Use [TextureTable](../../Packages/NGIN.Graphics/include/NGIN/Graphics/TextureTable.hpp)
when the number of logical textures exceeds a shader's descriptor count.
A table belongs to one device. Use a single publishing thread and keep the
device alive through the last snapshot.

1. Set limits for logical slots, live image payload bytes and live staging
   bytes. `Reserve` returns a stable `TextureId` for a material. `Release`
   invalidates the ID across all future requests, including fallback lookups.
2. Call `Publish` with the full description, the first available mip index
   and consecutive tightly packed byte spans. Each call uploads a complete
   replacement, including any lower-resolution levels you want to retain.
   The physical top level must meet the format's allocation requirements.
   For BC textures start on a multiple of four and include smaller mips in
   that chain. A failed publish keeps the old version.
3. Call `Snapshot` with the visible IDs in material order, the pipeline's
   array size and an optional resident fallback ID. It deduplicates versions
   and pads unused descriptors. Copy `Entries()` into the frame's structured
   buffer. Each `uint4` contains the descriptor index, first source mip,
   resident level count and revision. LOD zero addresses the first resident
   mip. Split draws into smaller windows if too many distinct IDs are visible.
4. Import each level of `Views()[i]` with `Access::FragmentRead` and
   `Ready(i)` and declare the same reads on the sampling pass. Bind
   `Textures()` while the snapshot is alive. After recording, command
   lists retain their versions independently until discarded or completed.

`Trim` evicts the least recently used publications while keeping material
IDs valid. `Usage().publishedBytes` falls immediately. `imageBytes` counts
encoded payloads including retired versions pinned by old frames. It excludes
driver allocation overhead. `stagingBytes` includes row and offset padding.
On budget exhaustion the table collects completed work once and returns
`OutOfMemory` if space is still unavailable. Defer the upgrade or trim more
publications. Allow overlap between the old and new chains when budgeting.

The [streaming check](../../Examples/Hello.Graphics/src/Streaming.cpp)
submits three graph frames before waiting and verifies both detail and
coarse samples after every version has been evicted.

### Filter a resident mip chain

For one sampled `Texture2D`, pass `Binding{.mipChain = levels}` where
`levels` contains consecutive handles from a single layer through the last
level. This supports a resident tail while higher-resolution levels upload.
Level zero in the shader names the first supplied handle. Declare every
bound level as a read, even when a sampler limits LOD. The recorder checks
order, layer identity, access and completeness, then pins every level.
Passing a single texture handle still selects only one subresource.

Use the following for tiling materials with up to 8× anisotropy. Nearest
filtering and clamped edges are the defaults. Linear filtering interpolates
across levels. The optional `minLod` and `maxLod` bounds are inclusive
and range from zero through 32. Anisotropy above one requires linear
filtering. Vulkan caches up to 256 distinct custom samplers per device.
OpenGL shares one sampler across the program. [Vulkan sampler parameters](https://docs.vulkan.org/refpages/latest/refpages/source/VkSamplerCreateInfo.html).

```cpp
const Binding sampler{.filter = Filter::Linear,
    .sampling = {.maxAnisotropy = std::min(8u, device.Info().maxAnisotropy), .repeat = true}};
```

`RGBA8Srgb` decodes RGB when sampled and encodes RGB on color writes.
Alpha stays linear. If `bcTextures` is true the provider also supports
BC1, BC3, BC5 and BC7 UNORM textures, with sRGB options for BC1, BC3 and
BC7. These accept copies and sampling. Provide encoded blocks with base
dimensions divisible by four. A copy starts on block boundaries and
ends at a boundary or image edge. Use `BlockExtent` and `BytesPerBlock`
to compute row size. BC1 uses eight bytes per 4 × 4 block, the others
use sixteen. The aligned pitch is per block row, even for the final 1 × 1
mip. [Vulkan image copies](https://docs.vulkan.org/guide/latest/image_copies.html)
and [D3D12 copy footprints](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_placed_subresource_footprint).

The [texture test](../../Examples/Hello.Graphics/tests/Texture.cpp) checks
exact upload and readback bytes, decoded midtones, trilinear interpolation
and a sampler clamped to a single level in a tail. Run
`ctest --test-dir <graphics-build> -R Texture -V` with the Hello.Graphics build.

## Record and retire work

1. Create buffers, images and pipelines before recording. Device-local
   resources start in `Access::Undefined`. Upload buffers start in
   `CopySource` and readback buffers in `CopyDest`. Host writes use upload
   memory. Full-image transfers use a row pitch in bytes divisible by 256.
2. Open one `CommandRecorder` per worker with `Device::Record(role)`.
   Keep each recorder on a single writer. A barrier names the actual previous
   access and the next access. Issue barriers outside rendering, including
   write-to-write dependencies. A graphics pipeline must match the target
   format and depth mode. Select `GreaterEqual` and clear depth to zero for
   reversed depth. Use 32-bit indices and the five-field
   [indexed draw layout](../../Packages/NGIN.Graphics/include/NGIN/Graphics/Types.hpp).
3. Close each list once. Submit one list or a span on the same physical
   queue. `QueuePoint` identifies the device, physical queue and timeline
   value. When a resource changes queues, include a wait on its last use
   with the first consumer access. `Undefined` in a wait covers all stages.
   Queue roles can share one physical queue. Compare `Info().queues` before
   assuming overlap.
4. `Destroy` invalidates the handle immediately. Previously recorded lists
   retain the underlying allocation and descriptor contents. Discarding an
   unsubmitted list releases its references. Successful submission moves
   them to the queue until completion. Reusing an index advances its
   generation. A handle from a different device always fails validation.
5. Limit frames in flight in the host. Use `Poll` or `Wait` on the point
   for a frame slot before reusing it. Call `Collect` to retire completed
   batches on other queues. To read results, transition the destination
   to `HostRead` and wait for completion. A recorded or pending reference
   prevents CPU access even if the buffer is mapped.

Discard a recorder on a recording error. On a submission failure, earlier
successful submissions remain in flight. The device preserves the first
reported `DeviceLost` error and stops accepting GPU work. Drop old recordings,
swapchains, caches and handles before recreating the device and rebuilding
the renderer's assets. Object destruction remains available after loss.

## Render a shadow map

Create a `D32Float` texture and a vertex-only pipeline with
`colorFormat = Format::NoColor` and `depth = DepthMode::LessEqual`.
Leave the fragment shader empty and disable blending. `NoColor` is a
pipeline setting and cannot be used to allocate a texture. Transition
the map to `DepthWrite`, then call `BeginRendering({}, {}, shadowMap)`.
The map determines the viewport and clears to 1 by default. Draw the
casters, end rendering and transition the map to `FragmentRead` before
sampling it. Use texture loads or nearest filtering for portable depth
reads. The [harbor passes](../../Packages/NGIN.Renderer.Harbor/src/Renderer.cpp)
declare these accesses to the graph and share one map across the reflected
and main views.

For masked casters set `PipelineDesc::maskedDepth` and supply a pixel
shader that performs a coverage test without producing any color outputs.
See [the coverage shader](../../Examples/Hello.Graphics/tests/Mask.ps.hlsl).
The shader compiler validates the output mask against the declared targets.

## Trace opaque triangles

When `device.Info().rayQueries` is true, call
`device.CreateAccelerationStructure(positions, &ready)` with a nonempty
span of finite `std::array<float, 3>` world positions. Each consecutive
triple forms one opaque triangle. The build copies the input before
returning and submits a dedicated graphics command list. It builds a
single geometry and one identity instance with mask `0xff`. The zero-based
primitive index maps directly to the triangle's input order. Allocation,
build and ray traversal costs belong in the application's GI budget.

Use the [query shader](../../Examples/Hello.Graphics/tests/Triangles.ray.cs.hlsl)
pattern with `BindingLayout{0, BindingType::AccelerationStructure}` and
`Binding{scene}` at `t0`. One acceleration structure is supported per
compute pipeline. It remains immutable in `Access::ComputeRead`. No
caller barrier is permitted. With `RestrictTo`, declare that access.
On the graphics queue the first dispatch may immediately follow creation.
To query on another physical queue, pass the optional `QueuePoint* ready`
at creation and submit the consumer with
`WaitPoint{ready, Access::ComputeRead}`. Subsequent queue changes also
require the ordinary dependency on the last use.

For changing positions, opt in with
`device.CreateAccelerationStructure(positions, &ready, true)`, then call
`device.RefitAccelerationStructure(scene, updatedPositions, &ready)`.
Refit updates both levels into new storage and returns a separate handle.
Keep the same triangle count and order. The API checks count and finite
positions. The caller preserves triangle identity. Both handles can be
queried or refitted again. Pass the new ready point to the first consumer
on another queue. Reads of the source may overlap the refit.

Build a new structure when topology changes. Destroy the old handle
after recording its last use. Command lists retain the source and result
through GPU completion. Budget for both until the refit retires. Only
the build or refit command retains its input and scratch. The separate
[D3D12 refit experiment](../../Examples/Hello.Graphics/README.md#measure-inline-ray-shadows)
uses its own device. In-place refit and procedural geometry are outside
the portable API.

## Write typed images on compute

When `DeviceInfo::maxStorageTextures` permits, create a texture with
`TextureDesc::storage` enabled. Use a single 2D view per binding.
`RWTexture2D<float>` maps to `R32Float`, and `RWTexture2D<float4>` maps
to `RGBA32Float`. The binding layout must carry the matching
`storageFormat`. For example, an image declared at `u2` uses
`BindingLayout{2, BindingType::StorageTexture, 0, 1, Format::R32Float}`.
These typed formats support reads and writes. Other formats require
an explicit conversion. [D3D12 typed UAV support](https://learn.microsoft.com/en-us/windows/win32/direct3d12/typed-unordered-access-view-loads).

Use `Access::ComputeWrite` for the whole storage dispatch. Insert a
write-to-write dependency before a second dispatch that uses the same
view as storage. Use a separate pass and transition to `ComputeRead` or
`FragmentRead` for sampling. When declaring the graph write, preserve
the previous version if any invocation reads old contents. Image loads
and stores in one dispatch still require a race-free shader.

## Render to several attachments

`BeginRendering` handles a single color or depth target or both. Use
`BeginAttachments` to choose load and store behavior independently and
to supply more color outputs. Each target requires the same width and
height. Bind each 2D view at most once. `DeviceInfo::maxColorAttachments`
is capped at eight. Check `independentBlend` before mixing opaque and
premultiplied outputs. Each extra `ColorTarget` corresponds to one more
consecutive shader output starting with `SV_Target1`.

```cpp
const std::array extra{ColorTarget{Format::RGBA16Float, true}};
PipelineDesc draw{.vertex = vertex, .fragment = fragment,
                  .colorFormat = Format::RGBA8, .depth = DepthMode::GreaterEqual,
                  .additionalColors = extra, .depthReadOnly = true};
const std::array outputs{ColorAttachment{.target = albedo, .preserve = true},
                         ColorAttachment{lighting, {0, 0, 0, 1}}};
auto started = cmd.BeginAttachments(outputs, {.target = depth, .preserve = true, .readOnly = true});
```

By default the pass clears and stores. `preserve` loads existing pixels.
`discard` allows the provider to drop contents at the end of the scope.
Never read discarded contents until they have been replaced. On the graph,
declare each color write and its preserve flag. For read-only depth
testing use `Access::DepthRead`, load and keep the depth image, and set
`depthReadOnly` on every pipeline. Sampling the same depth view requires
a separate scope. [Vulkan attachment operations](https://docs.vulkan.org/refpages/latest/refpages/source/VkRenderingAttachmentInfo.html)
and [D3D12 independent blend state](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_blend_desc).

## Plan a frame

Import each external buffer or texture with its current access and, when
needed, a producer queue point from an earlier frame. Use
`Graph::CreateTexture` for graph-local targets and `Graph::CreateBuffer`
for temporary device buffers. Declare one access per resource per pass.
A write replaces the previous contents of its declared region unless its
`preserve` field is true. Set this flag for accumulation, load operations
and counters initialized by another pass. A read needs an initialized import
or a previous writer.

Use `Graph::ImportBuffer` with the actual byte capacity for partial copies.
The [copy range guide](../../Packages/NGIN.RenderGraph/README.md#copy-ranges)
shows how to let an independent read and write proceed on separate queues.
The compiler rejects reads across uninitialized bytes. The recorder checks
the actual transfer against each declared interval, including padded rows
in texture copies.

`Compile(outputs)` follows the last writers of exported imports and passes
marked `sideEffect`. It removes unneeded passes and orders surviving uses,
including read-before-overwrite hazards and explicit `after` dependencies.
Inspect `Plan::Passes()` for barriers, consumer scopes and waits.
`Plan::Inspect()` returns a printable schedule including dependencies,
physical slots, inclusive lifetimes and the transient payload peak.
Pass the frame's submission points and drained timestamp samples to
`Inspect(points, samples)` to include measured GPU durations. The peak
counts each allocated texture and buffer slot once, excluding imports,
padding and driver overhead. Compare with `logicalBytes` before reuse.
Scheduled pass names label native
command lists in D3D12 and Vulkan validation runs. A callback
may bind pipelines and use only its declared resources. The graph supplies
transitions. Resolve a logical texture or buffer through `resources[handle]` in the
callback. The public recorder rejects undeclared references and extra
barriers in a graph pass.

The graph reuses a physical allocation only when the descriptors match and
the previous last use precedes the new first use on a queue or through a
chain of waits. Its previous layout carries over. Unordered work keeps
separate allocations. Inspect `PhysicalTextureCount()` and `PhysicalBufferCount()` or compare with
`Compile(outputs, false)` to disable reuse. The
[reuse test](../../Examples/Hello.Graphics/src/Transients.cpp) checks
both plans against the same reference pixels.

Use `Plan::Execute` for sequential recording. For parallel recording, call
`Allocate(device)` once per frame, then `Record(device, i, *resources)`
for each scheduled pass. Join workers and pass the lists to `Submit` in
plan order. The frame allocation object can be dropped after recording.
The device must outlive it. Reimport changed external states for the next
frame. The graph conservatively orders overlapping intervals and uses
whole-resource declarations for shader, index and indirect accesses.

## Measure GPU passes

Check `device.Info().gpuTimestamps` before calling `device.SetGpuTiming(true)`.
The flag covers all exposed queues. Timing starts disabled. Switching it
affects subsequently opened recorders, including graph passes. Unsupported
devices, including the current OpenGL provider, return `Unsupported` on
enable. Applications can keep rendering without samples.

Keep the queue points returned by `Plan::Execute` or `Plan::Submit`. Call
`device.DrainGpuTimings()` once per frame to poll queues and take the
latest 2,048 completed list samples. Each `GpuTiming` owns its label, queue
point and interval in nanoseconds. A batch submitted directly to the device
can have multiple samples sharing one point. The graph submits one list per
pass. Use `plan.PassTimings(points, samples)` to match a frame by device,
queue and submission value in plan order. Keep any earlier matches when
merging successive drains. Empty entries represent missing samples, while
zero is a valid interval for work below the counter resolution.

For a span across lists on **one device and queue**, subtract the first
`beginTick` from the last `endTick` using unsigned arithmetic, mask the
difference to `validBits`, then multiply by `periodNs`. The two endpoints
must use the same counter properties. Keep the span shorter than one wrap.
This span includes idle gaps and queue waits. Do not compare counters across
queues or use them as a CPU clock.

The markers enclose pass barriers and commands. Vulkan resets two queries
in the recorder, writes at the all-commands stage and reads the valid
counter bits after timeline completion. [Vulkan timestamp queries](https://docs.vulkan.org/samples/latest/samples/api/timestamp_queries/README.html)
and [vkCmdWriteTimestamp2](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdWriteTimestamp2.html).
D3D12 resolves both markers to readback memory and converts the difference
using that queue's frequency after its fence signals. [D3D12 timing](https://learn.microsoft.com/en-us/windows/win32/direct3d12/timing)
and [ResolveQueryData](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12graphicscommandlist-resolvequerydata).
Both providers recycle query storage with their command recorders. Draining
adds no GPU wait. Pass intervals may include stalls, overlap on different
queues and change under instrumentation. Measure wall-clock frame delivery
separately. The [Hello.Graphics timing check](../../Examples/Hello.Graphics/)
verifies all six pass results alongside IDs and pixels.

## Shaders, windows and UI

Cook stages ahead of time. Call `ShaderCompiler::ValidatePipeline` before
creating a pipeline to compare the selected bytecode and binding layout.
Structured buffers are readable in compute, vertex, mesh and task shaders.
Compute shaders can write structured buffers. Both compute and fragment
stages support sampled 2D textures, fixed texture arrays and point or linear
samplers. Declare `ComputeRead` for a sampled compute texture, including
D32 after `DepthWrite`. Use `FragmentRead` for fragment sampling. The
[depth fixture](../../Examples/Hello.Graphics/src/Depth.cpp) exercises
cross-queue depth and color transitions. Use space zero and unique
register numbers. The [shader package](../../Packages/NGIN.ShaderCompiler/)
documents register and reflection limits. Pipeline cache data is optional,
device-specific and intended for trusted local storage. Keep the shader
bundle available for cold starts and rejected caches.

The host creates a native window and supplies its handles to
`CreateSwapchain`. Acquire one image, transition from its reported state to
`ColorAttachment`, render, then transition to `Present` and submit on the
graphics queue. Present once. Skip zero-sized windows. On `SurfaceChanged`,
release outstanding recordings and recreate that window's chain. Keep the
window and display alive until their last chain and recordings are gone.

When testing on Windows, run D3D12 debug-layer checks, then repeat with
[GPU-based validation](../../Packages/NGIN.Graphics.Backend.D3D12/README.md#runtime-contract).
Use a [current Khronos layer](../../Packages/NGIN.Graphics.Backend.Vulkan/README.md#native-checks)
for Vulkan presentation checks. Keep validation separate from frame timing.

For a Settings overlay, finish the scene rendering scope and call
`renderer->Record` before the present transition. It can upload resources
internally, so use a separate unrestricted recorder after graph work. Call
`OnSubmitted()` only after a successful submission. See the
[frame contract](../../Packages/NGIN.UI.Renderer.Graphics/README.md#frame-contract)
for packet ownership and upload retries.

## Windows HDR experiment

The default swapchain uses 8-bit SDR. On Windows, request
`SwapchainDesc::scRgb = true` on Vulkan or D3D12 for an FP16 linear surface.
Each creation checks the current monitor's DXGI color space and the native
surface's support for linear extended sRGB. No display settings are changed.
On `ErrorCode::Unsupported`, retry with `scRgb = false` and the SDR shader.
Recreate and recheck when the window moves between displays.

An accepted request returns `Format::RGBA16Float`. Output linear Rec. 709
values. A channel value of 1 represents 80 nits on the Windows HDR desktop.
Treat tone mapping and UI reference white as part of the output transform.
[Microsoft Advanced Color guidance](https://learn.microsoft.com/en-us/windows/win32/direct3darticles/high-dynamic-range).
The [desktop test](../../Examples/Hello.Graphics/tests/Hdr.cpp) verifies
unclamped offscreen values and presents on a hidden window. Optical output
still requires an active HDR monitor and a calibrated comparison.

See the [full-frame lighting comparison](../../Examples/Hello.Graphics/README.md#compare-forward-and-deferred-frames)
for an example of using the same view data and tone mapper across two graph
layouts. The check compares every output pixel before measuring the paths.

## Qualification boundary

The current surface has single-sample 2D views over individual mips and layers,
sampled mip tails, up to eight color targets and optional D32 depth.
HDR color is supported offscreen,
with experimental Windows presentation. Vulkan uses a single queue family and requires
swapchain maintenance extensions for presentation. D3D12 uses three direct
queues. Identical-texture reuse does not cover aliasing distinct native
objects in overlapping heap ranges. Texture residency is managed explicitly by
the caller. The graph has no overlapping view scheduler or automatic recovery policy.

The harbor streams complete images at different resolutions under a budget
for published texels. Sparse hardware residency, profiling under
sustained memory pressure and wider hardware coverage remain part of the
[adoption gates](../plans/ngin-graphics-proposal.md#what-must-pass-before-adoption).
Software Vulkan runs cannot establish throughput or queue overlap on hardware.

To run the portable checks without an SDK or display, use the same commands
as CI from the repository root.

```sh
cmake -S Packages/NGIN.RenderGraph -B build/graphics-contract -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_GRAPHICS_BUILD_TESTS=ON -DNGIN_RENDER_GRAPH_BUILD_TESTS=ON
cmake --build build/graphics-contract --target NGINGraphicsTests NGINRenderGraphTests
ctest --test-dir build/graphics-contract --output-on-failure --no-tests=error
```

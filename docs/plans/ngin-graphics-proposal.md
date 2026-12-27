# NGIN.Graphics for a AAA game engine

**Architecture proposal for review · Windows and Linux first**

> **Implementation status.** The [graphics guide](../guides/ngin-graphics.md)
> documents the experimental packages and their current limits.
> [Hello.Graphics](../../Examples/Hello.Graphics/) exercises native rendering,
> streaming and scheduling. [Graphics.Harbor](../../Examples/Graphics.Harbor/)
> combines camera motion, lighting, shadows and texture streaming in an
> interactive scene. The [first Windows hardware run](measurements/briar-win-4080.md)
> covers both APIs on one RTX 4080. The broader adoption gates remain open.

Build an optional C++23 rendering hardware interface (RHI) called **`NGIN.Graphics`**
with **native Direct3D 12 and Vulkan backends**. Give the engine control over
which work runs on each queue, when memory can be reused, and what the GPU
waits for. Put frame scheduling in a separate render graph above the RHI.
Keep the RHI usable by offline tools, compute workloads and custom renderers.

**Exclude SDL_GPU from the graphics stack.** A game must be able to build, run
and present without linking SDL. Existing SDL-based desktop applications can
continue to use their current UI backend. Use NVRHI as a reference and a
credible alternative to building the backends, with no dependency on it in
the recommended design.

The first milestone is the same GPU-driven scene on **Windows/D3D12,
Windows/Vulkan and Linux/Vulkan**. Both native APIs must influence the contract
before it stabilizes. Prove the design under streaming, parallel recording,
memory pressure and GPU latency before committing engine content to it.

The original source review used NGIN `81cfa5c` and NVRHI `648f745` and
included no performance measurements. The operating systems are confirmed. The hardware
floor, test loads and performance limits below are proposals for calibration.

## Why own the native backends?

[NVRHI](https://github.com/NVIDIA-RTX/NVRHI/blob/648f745142a929a1a61c91799a3be1f6969bbcf8/README.md)
already targets the right PC APIs. It supports parallel command recording,
multiple queues, ray tracing and mesh pipelines. It exposes heap placement,
native resource wrapping and optional automatic barriers. Adopting it directly
would save substantial backend work. The deciding issue is how much control
the render graph should have over the generated native commands.

| Decision | Evidence from the reviewed revision | Consequence for NGIN |
| --- | --- | --- |
| Who controls synchronization? | NVRHI's [public state API](https://github.com/NVIDIA-RTX/NVRHI/blob/648f745142a929a1a61c91799a3be1f6969bbcf8/include/nvrhi/nvrhi.h#L349) expresses combined usage states. Its [Vulkan submission path](https://github.com/NVIDIA-RTX/NVRHI/blob/648f745142a929a1a61c91799a3be1f6969bbcf8/src/vulkan/vulkan-queue.cpp#L136) waits at the top of the pipeline. | We want each dependency to specify the first consuming stages, so unrelated work can proceed when the hardware permits it. |
| Who transfers ownership? | The reviewed [Vulkan buffer path](https://github.com/NVIDIA-RTX/NVRHI/blob/648f745142a929a1a61c91799a3be1f6969bbcf8/src/vulkan/vulkan-buffer.cpp#L118) requests exclusive sharing. The [standard barriers](https://github.com/NVIDIA-RTX/NVRHI/blob/648f745142a929a1a61c91799a3be1f6969bbcf8/src/vulkan/vulkan-state-tracking.cpp#L249) ignore queue-family indices. | An exclusive resource crossing families with its contents intact needs an explicit ownership plan. We want the graph to choose transfers, compatible sharing or a different schedule. |
| Who keeps bindless resources alive? | NVRHI's [programming guide](https://github.com/NVIDIA-RTX/NVRHI/blob/648f745142a929a1a61c91799a3be1f6969bbcf8/doc/ProgrammingGuide.md) assigns descriptor-table lifetime and hazard management to the caller. | The engine still needs a resource registry, visibility rules and safe descriptor retirement during streaming. |
| Who owns the window and device? | The [NVRHI integration tutorial](https://github.com/NVIDIA-RTX/NVRHI/blob/648f745142a929a1a61c91799a3be1f6969bbcf8/doc/Tutorial.md) expects native device creation, swapchain setup and presentation outside the library. | Both approaches require platform integration and a recovery policy. |

These are differences in control. Only a benchmark can establish their cost.
An engine using a single Vulkan queue family could accept many of these
tradeoffs.

**Recommendation.** Own the mapping from graph dependencies to native commands.
Wrapping another RHI would add a second translation layer at precisely this
boundary. The cost is permanent responsibility for two implementations, driver
issues, capture tooling, shader compatibility and a hardware test lab. Assign
owners for both APIs and the shared tests from the start. If that commitment
is impractical, evaluate direct adoption of NVRHI against the same workload
before investing in a partial wrapper or a long-lived fork.

## Where it belongs in NGIN

The [architecture overview](../architecture/overview.md) separates project
tooling from optional libraries. The game selects the concrete backends at
startup. Each arrow below points to a runtime dependency.

```text
Game / editor
  ├─► Engine renderer ───────────────────► NGIN.Graphics
  │      └─► NGIN.RenderGraph ───────────► NGIN.Graphics
  ├─► NGIN.Graphics.Backend.D3D12 ───────► NGIN.Graphics
  ├─► NGIN.Graphics.Backend.Vulkan ──────► NGIN.Graphics
  └─► NGIN.UI.Renderer.Graphics ─────────► NGIN.Graphics
         └─► NGIN.UI
```

| Proposed owner | Responsibilities |
| --- | --- |
| `NGIN.Graphics` | Portable device, memory, resource, binding, pipeline, command, queue, presentation and diagnostic contracts. A validation layer can wrap any device. |
| `NGIN.Graphics.Backend.D3D12` and `NGIN.Graphics.Backend.Vulkan` | Native adapter discovery, device creation, queues, memory placement, command recording, synchronization, swapchains and optional native interop headers. |
| `NGIN.RenderGraph` | Versioned resources, pass dependencies, transient placement, queue scheduling and barrier generation. Any renderer can use the RHI directly. |
| Engine renderer | Scene extraction, visibility, materials, lighting, shadows, temporal history, quality policy and streaming priorities. ECS supplies snapshots through an engine adapter. |
| `NGIN.UI.Renderer.Graphics` | UI textures and packet recording into a host-owned target. The game controls input, windows and presentation. |
| `NGIN.ShaderCompiler` | Host tool for offline compilation, reflection, variant selection, compatibility checks and packaging. |

Start with independently consumable libraries under `Packages/` and expose each
through a `.nginpkg`. Keep platform SDKs private. A Windows product may link both
backends and select a factory in C++. Linux selects Vulkan. Use existing
[conditional dependencies](../reference/project-manifest.md) because a single
[capability requirement](../reference/package-manifest.md) resolves to one provider.
Keep SDK targets in [CMake adapter bindings](../architecture/decisions/0007-backend-integration-boundary.md).
The [Composition Graph](../reference/composition-graph.md) resolves build inputs.
The render graph schedules a frame at runtime. Neither needs new manifest syntax.

Reuse Base's [CPU allocators](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Memory/LinearAllocator.hpp)
for scratch storage and accept an optional [executor](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Execution/ExecutorRef.hpp)
for recording jobs. GPU memory and GPU completion have their own rules. A
completed CPU task only proves that recording finished. Core, Log, Reflection,
ECS and UI stay outside the RHI dependency chain.

## What every backend must express

### Device selection and feature requirements

Use a named set of requirements in C++ for the first scene. Query and log
actual limits, enabled features, adapter identity and driver version. An explicit
request for an unsupported backend fails with a list of missing requirements.
Only an application that requests automatic selection may try another backend.

| Requirement for the initial PC workload | D3D12 | Vulkan |
| --- | --- | --- |
| Graphics, compute and transfer | Direct queue with compute and copy queues where useful | Vulkan 1.3, [synchronization2 and dynamic rendering](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceVulkan13Features.html), [timeline semaphores](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceVulkan12Features.html) and appropriate queue families |
| GPU-driven drawing | [`ExecuteIndirect`](https://learn.microsoft.com/en-us/windows/win32/direct3d12/indirect-drawing) with a draw-indexed command signature and a count buffer | [`vkCmdDrawIndexedIndirectCount`](https://docs.vulkan.org/refpages/latest/refpages/source/vkCmdDrawIndexedIndirectCount.html) with `drawIndirectCount`, `multiDrawIndirect` and `drawIndirectFirstInstance`. Check the maximum draw count at startup. |
| Material texture indexing | Shader-visible descriptor tables with [non-uniform indexing](https://learn.microsoft.com/en-us/windows/win32/direct3d12/resource-binding-in-hlsl) and verified binding-tier limits | [Descriptor indexing](https://docs.vulkan.org/guide/latest/extensions/VK_EXT_descriptor_indexing.html) with the required sampled-image non-uniform indexing and array limits |
| Explicit barriers | Use [enhanced barriers](https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html) when [supported](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_feature_data_d3d12_options12). Qualify a [legacy mapping](https://learn.microsoft.com/en-us/windows/win32/direct3d12/using-resource-barriers-to-synchronize-resource-states-in-direct3d-12) separately if the hardware floor needs it. | Map stage, access, layout and ownership to [Vulkan synchronization](https://docs.vulkan.org/guide/latest/synchronization_examples.html). |

Require enhanced barriers on the initial D3D12 test machines. Choose the shipping
floor from the intended GPU and driver list. Record actual binding capacities,
format support, sample counts, alignments and timestamp precision. Keep ray
tracing, mesh shaders, sparse residency, variable rate shading and
[SM 6.6 direct heap indexing](https://microsoft.github.io/DirectX-Specs/d3d/HLSL_SM_6_6_DynamicResources.html)
individually queryable. Each optional path needs its own workload and fallback
policy. Avoid emulating an unavailable GPU feature through a hidden CPU pass.

### What a renderer sees

The proposed C++ surface lives in `NGIN::Graphics`. Keep native SDK objects
inside backend-specific headers. Use a device-local dispatch table selected
once at creation, with a thin recorder that writes directly to the chosen
backend. Measure that dispatch cost against native recording.

| Proposed type | Contract |
| --- | --- |
| `Device` | Owns queues and resource registries. Creates heaps, buffers, textures, views, samplers, binding layouts and pipelines. Returns structured errors on failure. |
| `CommandRecorder` | Move-only, with one writer. Records copies, barriers, rendering scopes, draws, dispatches, timestamps and debug markers. Closing it yields a single-use command list. |
| `Submission` and `QueuePoint` | A submission groups command lists and waits with their consumer stages. Successful submission returns a queue point that other queues can wait on and the CPU can poll. |
| `Swapchain` and `AcquiredImage` | A swapchain lends an image with acquire synchronization. The host must present it once or retire it through an explicit recovery path. |
| `RenderGraph` in the separate graph library | Produces the same command lists and submissions available to direct callers. Graph resource IDs expire with their graph and cannot escape into persistent materials. |

### Recording, synchronization and lifetime

- **Record in parallel.** Give each worker an exclusive command recorder,
  allocator or [command pool](https://docs.vulkan.org/guide/latest/threading.html),
  upload slice and transient descriptor space.
  Serialize submissions per physical queue. Submit lists, waits and signals as
  one batch so another thread cannot accidentally consume a pending wait.
- **Name the dependency.** A barrier carries the affected byte range or image
  aspects, mips and layers, producer and consumer stages, accesses, image
  layouts and any queue ownership change. Express same-layout storage hazards
  and memory aliasing explicitly. A backend may widen a scope for correctness
  and should expose that widening in diagnostics.
- **Separate queue identity from queue role.** Graphics, compute and transfer
  may map to the same queue. Use a monotonic completion value per physical
  queue, backed by a D3D12 fence or Vulkan timeline semaphore. A submission
  returns a queue and value. Collapse redundant waits when roles share a queue.
  [Multiple Vulkan queues](https://docs.vulkan.org/guide/latest/queues.html)
  do not guarantee simultaneous execution.
- **Retain what was recorded.** Use typed, device-scoped handles with generations.
  A recorded list pins its resource versions until discarded or submitted.
  Submission transfers those pins to completion tracking. Releasing a public
  handle invalidates new uses immediately. Recycle the storage only after all
  referencing queues have finished. Apply the same rule to command allocators,
  pipelines, descriptors, upload spans and imported resources.
- **Keep overhead measurable.** Resolve handles and collect unique references
  in batches. Keep heap allocation, global locks and per-draw reference counting
  out of steady-state recording. Validate aggressively in development builds.
  Expose errors for invalid usage, exhaustion, unsupported features and device
  removal with the operation, native code and named object.

For example, a texture last read at graphics value 82 and compute value 47
cannot be reclaimed at graphics 83 while compute is still at 46. Values on
different queues are incomparable. Include a test that deliberately delays
compute, destroys the texture and tries to reuse both its memory and descriptor.

### Memory and bindless streaming

Expose memory requirements, heap classes, alignment, dedicated allocations,
placed resources, views, mapped upload and readback ranges, and non-coherent
flush or invalidate operations. Keep committed allocations for cases that need
them. Suballocate persistent pools and reserve separate transient heaps.
Track requested, committed, resident where known, pending-retirement and peak
bytes per class. Report fragmentation and allocation failures.

Use [DXGI budget queries](https://learn.microsoft.com/en-us/windows/win32/api/dxgi1_4/nf-dxgi1_4-idxgiadapter3-queryvideomemoryinfo)
and [Vulkan memory budgets](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_memory_budget.html)
where available. Treat budgets as changing estimates. When telemetry is absent,
report that and use an explicit configured cap. Under pressure the engine can
defer uploads, shed unpinned high mips or reduce transient resolution. Bound
the upload queue and report backpressure before exhausting memory.

A material holds a logical texture ID. A versioned GPU indirection table maps
that ID to a descriptor. To stream a replacement, allocate a new resource and
slot, upload it, and publish a new table version only to work ordered after the
upload. Old frames keep their old mappings. Track reachable resources by table
page or declared residency set, including resources reached only by shader
indexing. Keep a valid fallback texture for unavailable content. Reclaim a
slot only when every older table that could reference it has retired.

## A frame that tests the architecture

Use a repeatable scene of instanced meshes with streamed materials, moving
cameras, shadows and a settings overlay. Start with **100,000 candidate
instances, 4,096 material textures and three frames in flight** as stress
inputs. Use a smaller deterministic scene for exact checks. Calibrate texture
dimensions and mip residency against the target memory budget.

| Pass | Queue role | Dependency that must be visible in a capture |
| --- | --- | --- |
| Upload | Transfer | Copy changed transforms and texture mips into fresh ranges. Signal upload completion. |
| Cull and compact | Compute | Read transforms after upload. Write visible instance IDs, indexed draw arguments and bounded draw counts per pipeline group. |
| Shadow and opaque | Graphics | Consume arguments and counts as indirect reads, IDs as shader or vertex input reads, and ready texture versions as sampled reads. Write depth and scene color. |
| Lighting and post-processing | Compute or graphics | Read the declared depth and color versions. Produce a new output. Schedule independent work concurrently only when measurements support it. |
| UI and display | Graphics | Composite premultiplied UI over the scene, apply the selected display transform, transition the acquired image for presentation and present once. |

**The key test is culling into indirect draws.** The indirect command processor
reads the count and arguments. The vertex stage reads the visible IDs. On a
single queue, order storage writes before the appropriate reads. Across queues,
signal the producer and make the consumer wait before its first dependent
access. Include [Vulkan ownership transfers](https://docs.vulkan.org/spec/latest/chapters/synchronization.html)
where required and [D3D12 queue fences](https://learn.microsoft.com/en-us/windows/win32/direct3d12/user-mode-heap-synchronization)
with legal resource transitions. Avoid CPU readback to determine draw count.

Use one portable indexed draw record containing index count, instance count,
first index, signed vertex offset and first instance. Verify its layout against
[Direct3D](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_draw_indexed_arguments)
and [Vulkan](https://docs.vulkan.org/refpages/latest/refpages/source/VkDrawIndexedIndirectCommand.html).
Test zero visible instances, capacity overflow, negative vertex offsets and
nonzero first instance. Pass the visible object ID through
an instanced vertex attribute so the shader does not depend on implicit base
instance arithmetic. Check for out-of-bounds writes in the culling shader
even if the draw API clamps its count.

### How the graph compiles that frame

1. Passes declare reads and writes to resource versions and ranges. Imported
   images and temporal history carry entry state, external waits and required
   exit state. Reject cycles, undefined reads and incompatible simultaneous uses.
2. Keep passes reachable from observable outputs, including readbacks and
   external side effects. Schedule against actual queue topology. Generate
   barriers and submission batches before recording workers begin.
3. Alias compatible transient allocations only when the last use of one is
   ordered before the first use of the other **on every relevant queue**.
   A linear pass listing is insufficient. Emit the native alias dependency and
   initialize the new contents. Keep overlapping resources separate.
4. Record independent batches in parallel. The graph owns synchronization for
   declared resources. A direct RHI client supplies the same barriers itself.
   Native SDK passes must declare borrowed objects, queue, waits, signals and
   final state. Invalidate cached bindings after external commands.
5. Export a capture with pass times, waits, barriers, heap ranges and reasons
   for each dependency. Provide switches for one queue, serial recording and
   disabled aliasing. Compare outputs with each optimization disabled.

Use a capture to identify what held up the first opaque draw and which
allocations were alive at the memory peak.

## Shaders, pipelines and frame pacing

Use HLSL and a pinned [DirectX Shader Compiler](https://github.com/microsoft/DirectXShaderCompiler)
on the build host. Produce DXIL for D3D12 and [SPIR-V for Vulkan](https://github.com/microsoft/DirectXShaderCompiler/blob/main/docs/SPIR-V.rst).
Define a shared binding convention with explicit register spaces, descriptor sets,
samplers and small per-draw constants. Reflect both outputs into a versioned
layout. Verify byte offsets, strides, array lengths, stage visibility and binding
types against the CPU representation. Fail the content build on a mismatch.

NGIN.Base [stores matrices row-major](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Math/Matrix.hpp)
and [builds projections for column vectors](../../Dependencies/NGIN/NGIN.Base/include/NGIN/Math/Projection.hpp).
Use explicit HLSL `row_major` storage and `mul(matrix, vector)`. Set clip depth
to zero through one, define top-left pixel coordinates and handle the viewport
Y convention once in the backend. Test asymmetric geometry, winding, depth,
motion vectors and non-square matrices on both APIs.

Separate three artifacts with different invalidation rules.

| Artifact | Ownership and invalidation |
| --- | --- |
| Shader package | Cook offline. Key by source, transitive includes, compiler build, options, entry point, stage, target profile, defines and binding layout version. Strip unused variants and retain matching symbols for diagnostics. |
| Pipeline descriptions | Cook the expected combinations of shader identities, layout, vertex input, fixed state, attachment formats and sample count. Prewarm required pipeline state objects (PSOs) before entering a scene. |
| Native pipeline cache | Maintain per backend, adapter and compatible driver/runtime. Treat [Vulkan cache data](https://docs.vulkan.org/guide/latest/pipeline_cache.html) and [D3D12 pipeline libraries](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/nf-d3d12-id3d12device1-createpipelinelibrary) as disposable accelerators. Recover from stale or rejected entries using cooked inputs. |

Use an NGIN [host generator](../guides/generators.md) for reflection bindings
and the small conformance fixtures. The [action model](../../Tools/NGIN.CLI/src/ActionModel.cpp)
promotes source and header outputs into compilation. Verify binary pack delivery
separately through [staging](../reference/project-manifest.md). A clean staged
build must run without a shader compiler or paths into the source checkout.
Pin SDK and tool inputs, review distribution terms and ship required notices.

During development compile asynchronously, swap compatible pipelines at a
frame boundary and retire old versions after completion. For layout changes,
rebuild dependent bindings before publishing. Retain the last working version
on failure. In a shipping build every required PSO must be ready before use.
Record a missing variant as a content error and prohibit synchronous compilation
on the render thread.

## Windows, Linux and NGIN.UI

Keep window creation and events in the host. Pass typed native surface
descriptors through platform integration headers. On Windows use Win32 with
[DXGI flip presentation](https://learn.microsoft.com/en-us/windows/win32/direct3ddxgi/for-best-performance--use-dxgi-flip-model)
or Vulkan. On Linux qualify [Vulkan presentation](https://docs.vulkan.org/spec/latest/chapters/VK_KHR_surface/wsi.html)
on Wayland and X11/XCB. An offscreen device needs no display connection.
Make present mode, frame latency, color space and HDR support explicit choices.

An acquired image belongs to one swapchain generation. Handle resize, zero
extent, occlusion, display changes and surface loss independently per window.
Release all [DXGI backbuffer references before resize](https://learn.microsoft.com/en-us/windows/win32/api/dxgi/nf-dxgi-idxgiswapchain-resizebuffers).
For Vulkan keep presentation waits separate from rendering completion. Use
[per-image present semaphores](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)
and prove presentation has released old images before retiring the chain.
Avoid device-wide waits during ordinary rendering.

The [Settings host](../../Examples/NGIN.UI.Settings/src/GameHost.cpp) already
demonstrates scene ownership and a single presentation. Its [current renderer](../../Packages/NGIN.UI.Backend.SDL3/src/SDLGpuRenderBackend.cpp)
uses SDL's 2D calls. Reuse the panel and [retained surface](../guides/ngin-ui-surfaces.md)
in a native test host. Leave the existing example available.

The new adapter implements the [UI resource contract](../../Packages/NGIN.UI/include/NGIN/UI/Rendering.hpp)
needed by [text](../../Packages/NGIN.UI/include/NGIN/UI/NativeText.hpp) and
[images](../../Packages/NGIN.UI/include/NGIN/UI/Image.hpp). Copy packet data
or retain its owner across the UI-to-render-thread handoff. Translate handles
and declare atlas uploads before the overlay pass. Preserve scene contents,
batch order, pixel scissors, R8 glyph coverage and premultiplied blending per
[UI contract 1.3](../guides/ngin-ui-backend-authoring.md). The adapter never
presents. It supplies no window backend and should not advertise the workspace's
`NGIN.UI.Backend` capability.

## What must pass before adoption

**Build one common conformance executable and one representative scene.**
Keep shader inputs, assets, camera paths and expected results under version
control. Run both Windows backends on the same GPU, then repeat Vulkan on
Linux. Report GPU, driver, OS, compiler, clock policy, resolution, quality
settings and enabled features with every capture.

| Milestone | Evidence required to advance |
| --- | --- |
| 1. Native execution | Create devices, upload, run compute culling, issue counted indexed draws and read back an offscreen target on all three combinations. Compare visible IDs as sets against a CPU reference, assert exact counts and check pixels with documented tolerances. Run without SDL, Core, ECS or UI. |
| 2. Scheduling and memory | Exercise simultaneous recording, delayed queues, discarded lists, descriptor replacement, exhausted heaps, aliased textures and history across frames. Compare optimized output with serial, non-aliased execution. Verify graph errors on CPU and inspect native barriers in GPU captures. |
| 3. Playable frame | Run the stress scene with streaming, shadows, lighting, post-processing and the Settings overlay. Exercise two windows, resize, minimize, DPI changes and repeated swapchain recreation. Compare cold and warm starts and test a deliberately rejected pipeline cache. |
| 4. Release qualification | Run on representative AMD, NVIDIA and Intel hardware in the agreed support matrix. Test low-memory and unified-memory systems where targeted. Exercise driver updates, shader failures and injected device loss. Run a sustained camera loop and publish captures and percentile data for each supported configuration. |

### First implementation checks

The initial Linux run used GCC 15.2 and Mesa llvmpipe under WSLg with
Khronos synchronization validation. All 12 checks passed. The staged
application produced the expected visible ID sets and pixels, including
25,008 visible instances out of 100,032. The streaming check verified
4,096 material textures across three submissions. The temporary-target
check produced identical readbacks with reuse enabled and disabled.
The two-window XCB and native Wayland tests each passed ten consecutive
runs. Portable device and graph tests also passed with AddressSanitizer
and UndefinedBehaviorSanitizer.

MSVC 19.44 compiled and linked the Windows provider tests and a common
offscreen executable that imports D3D12, DXGI and Vulkan. For that link,
the Linux shader tool used Linux DXC for SPIR-V and Windows SDK DXC for
signed DXIL. The Windows host tool built with clang-cl. MSVC encountered
existing constexpr errors in NGIN.Base SIMD headers. Windows execution
policy blocked the newly built tests and host tool in that environment.
The [native Windows follow-up](measurements/briar-win-4080.md) built,
staged and ran the applications with clang-cl. It also exposed and fixed
D3D12 swapchain retirement, readback barriers and DXIL UI stage linkage.

### Representative scene

[Porto Lume](../../Examples/Graphics.Harbor/README.md) renders 75,647 triangles
with GPU visibility testing for 949 opaque groups. It uses a moving sun,
a depth-only shadow pass, planar reflections and a tone-mapped HDR scene.
Its disk worker streams resolution levels for eight materials. The 3 MiB
default budget counts published texels. In-flight images, staging and
driver allocations consume additional memory.

On Linux with Mesa llvmpipe under WSLg, the staged viewer presented 1,050
frames with Vulkan validation enabled. During a separate 960-frame capture
at 1280×720, the streamer published 46 replacements including 19 evictions.
The offscreen check varies texture detail, shadows, time and camera position
independently and checks the GPU visibility count. The Windows application
and its content and window tests linked with MSVC using the same shader
build arrangement described above. The later Windows hardware check
verified 598 and 698 visible groups on both APIs.

The large candidate set, 4,096-texture stress case and UI integration still
run separately in [Hello.Graphics](../../Examples/Hello.Graphics/README.md).
The initial software results cover rendering and build integration.
Native Linux hardware and long-duration memory checks are still pending.

### Proposed performance gates

Start with a 60 Hz reference run at 2560×1440, giving the whole game 16.67 ms
per frame. This is a measurement scenario. The title still needs to set its
actual CPU, GPU and memory budgets on named minimum and recommended machines.

- Compare a fixed command stream against hand-recorded native commands on the
  **same API and hardware**. Keep the graph schedule, shaders and draw count
  fixed. Over five runs of 10,000 warm frames, target at most 5% extra p95 CPU
  recording time. Record absolute times and variability. Investigate noise
  before treating small differences as regressions.
- Require zero steady-state per-draw heap allocations, zero render-thread PSO
  compilations, zero device-idle waits during playback and zero unbounded queues.
  Report p50, p95, p99 and worst frame times, including streaming spikes.
- Separately compare the whole frame with asynchronous queues and aliasing
  enabled and disabled. Measure GPU critical path, queue bubbles, peak memory,
  upload throughput and input-to-present latency. Keep an optimization only
  when it improves the intended budget without violating another one.
- Repeat a 30-minute streaming and camera loop under a reduced memory cap.
  After draining work, all temporary allocations and retired descriptors must
  return to their documented pool limits. Fail on stale references, corruption,
  validation errors or unexplained growth.

Use CPU tests for dependency analysis, range hazards, generations, queue
timelines and failure injection. Enable Vulkan synchronization validation and
D3D12 debug and GPU validation on dedicated correctness runs. Keep validation
out of timing runs. Capture named queues, passes, resources, PSOs, frame IDs
and submission values. On device loss, stop submitting, unblock waiters with
an error and preserve [D3D12 DRED](https://learn.microsoft.com/en-us/windows/win32/direct3d12/use-dred)
or [Vulkan fault data](https://docs.vulkan.org/refpages/latest/refpages/source/VK_EXT_device_fault.html)
where available. The host chooses controlled restart or device recreation.
Invalidate old handles and restore UI caches before accepting another frame.

**Next adoption decision.** Repeat the cull-to-indirect scene on a physical
Linux Vulkan device. Before stabilizing the public API, agree
on the minimum GPU and driver matrix, frame-rate targets, memory budgets
and which advanced features the first title requires.

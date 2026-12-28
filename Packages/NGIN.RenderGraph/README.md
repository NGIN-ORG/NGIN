# NGIN.RenderGraph

A graph describes one frame. The host chooses each pass's queue, resources,
dependencies and recording callback. See the [graphics guide](../../docs/guides/ngin-graphics.md)
for device setup, submission and timing.

## Temporary buffers and textures

Use `Graph::CreateBuffer` for device memory and `Graph::CreateTexture` for a 2D
target. Both return frame-local handles. Declare the handles in the pass list
and resolve them through the callback's `Resources`. The [native copy test](tests/Readback.cpp)
demonstrates both logical and physical buffer lifetimes.

The graph requires a write before the first read. A preserving write also
reads the previous contents. Export only imported resources. Keep upload,
readback and history memory in the caller and import those resources with
their current access and, when needed, the previous submission point.

Use `Plan::TextureLifetimes()` and `Plan::BufferLifetimes()` to inspect the
physical slot and inclusive first and last pass of each live allocation.
Each resource type has its own slot numbers. `PhysicalTextureCount()` and
`PhysicalBufferCount()` count native resources per frame. A slot can be
reused only after all users of the prior occupant are ordered before the
new lifetime by queue order or by dependencies. Texture dimensions and
formats and storage capabilities must match. Buffer sizes must match exactly because shader views
can query their element counts. `Compile(outputs, false)` disables both
forms of reuse for comparison.

Use `Plan::Inspect()` for a printable schedule before recording, or pass
submission points and drained GPU samples to annotate each measured pass.
`FrameReport::text` includes queue names, dependencies, external waits,
barrier counts, resource lifetimes and transient payload bytes. The plan
allocates all slots together, so its physical payload peak equals
`textureBytes + bufferBytes`. Compare that sum with `logicalBytes` to see
the savings from reuse. The report excludes imports and driver overhead.

## Copy ranges

Import a buffer with `Graph::ImportBuffer(buffer, byteCapacity, initial, ready)`
or use a graph-local buffer. Add a `Graphics::BufferRange{offset, size}` as
the fourth field of a `ResourceUse` to version a half-open interval of bytes.
An omitted range means the whole resource. The compiler rejects empty or
out-of-bounds intervals, reads across uninitialized bytes, incomplete
exports and ranges on untyped imports. It retains exactly the live writers
for a read or a preserving update. Each pass declares one access per handle.

```cpp
const Graphics::BufferRange half{512, 512};
graph.Add({"Copy second half", Graphics::Queue::Transfer,
    {{source, Graphics::Access::CopySource, false, half},
     {scratch, Graphics::Access::CopyDest, false, half}},
    [=](Graphics::CommandRecorder& cmd, const RenderGraph::Resources& resources) {
        return cmd.CopyBuffer(source, half.offset, resources[scratch], half.offset, half.size);
    }});
```

The graph supplies copy barriers and passes the scheduled regions to
`CommandRecorder::RestrictTo`. At recording time the actual buffer must
match its declared capacity. Buffer copies and padded texture rows must
fit inside the declared intervals. Shader, index and indirect bindings
still cover the whole physical view. Crossing between those uses and
partial copies orders the whole buffer. Split transients have dedicated
slots because separate queues may still be using different parts.

A read of the first half can proceed independently of a write to the
second. Writers remain ordered across queues even for disjoint intervals.
This follows the [D3D12 simultaneous access rule](https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html#single-queue-simultaneous-access).
Native memory barriers conservatively cover the entire buffer, matching
[D3D12 buffer barrier limits](https://learn.microsoft.com/en-us/windows/win32/api/d3d12/ns-d3d12-d3d12_buffer_barrier).
Vulkan uses the copy stage for both transfer reads and writes. The
[Vulkan synchronization specification](https://docs.vulkan.org/spec/latest/chapters/synchronization.html#synchronization-buffer-memory-barriers)
also allows narrower barrier scopes.

## Frame history

Include each persistent output in `Graph::Compile(outputs)`, then call
`Plan::CaptureHistory(output, points)` with the successful submission
points. This records the final access and retains the latest required
point for each physical queue. In the next graph, call
`ImportHistory(history)` before using the resource. When separate copy
passes updated independent regions, carrying only the final pass's
queue point can lose a dependency on an earlier transfer.

The host still owns the allocation. Keep the handle alive, use the
matching submission points and avoid intervening external writes. Use
different history resources for independent camera views. The [native
history test](tests/Readback.cpp) publishes two halves of a buffer from
different logical queues and reads both halves next frame with no CPU
wait between submissions.

## Texture declarations

The compiler checks graph-local texture uses against the requested
format. Block-compressed images support copies and sampling. For typed
compute stores, request a storage-capable format with `storage = true`
and declare `ComputeWrite`. Use a preserving write if the shader needs
the old contents. A `DepthRead` declaration requires initialized depth
and keeps its writer alive. Device-specific feature and size limits
are checked during allocation.

## Verification

From the repository root, use a C++23 toolchain, the Vulkan SDK and, on
Windows, an x64 developer prompt with a recent Windows SDK. To run only the
portable scheduler suite omit the native and validation options.

```sh
cmake -S Packages/NGIN.RenderGraph -B build/graph -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_RENDER_GRAPH_BUILD_TESTS=ON -DNGIN_RENDER_GRAPH_NATIVE_TESTS=ON -DNGIN_RENDER_GRAPH_VALIDATION=ON
cmake --build build/graph
ctest --test-dir build/graph --output-on-failure --no-tests=error
```

Use `-DNGIN_RENDER_GRAPH_SOFTWARE=ON` to allow software devices. The native
tests run Vulkan and, on Windows, D3D12. Both layouts and the split-range
test must reproduce the same bytes across the native queues.

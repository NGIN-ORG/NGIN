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
formats must match. Buffer sizes must match exactly because shader views
can query their element counts. `Compile(outputs, false)` disables both
forms of reuse for comparison.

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
tests run Vulkan and, on Windows, D3D12. Both layouts must reproduce the
same bytes through copies submitted on the graphics and transfer queues.

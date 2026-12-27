# NGIN.Renderer.Visibility

Add the optional `NGIN.Renderer.Visibility` package to a graphics product.
Create one `NGIN::Renderer::DepthPyramid` per frame in flight and resize it
with the camera depth target. Its device must outlive the pyramid.

1. Clear a graph-local D32Float target to zero. Draw only reliable current-frame
   occluders with reversed depth. Alpha-tested materials must preserve holes.
2. Call `AddPasses(graph, depth)` and declare both `even` and `odd` buffers
   as ComputeRead in the consumer. Reuse an idle slot with initial state
   ComputeRead. Synchronize queue changes using graph imports with completion
   points. No previous frame can veto a candidate.
3. See [the shader query](shaders/Visibility.hlsli) and [fixture](tests/Test.cs.hlsl).
   Supply a conservative projected box including animation, in top-left normalized
   coordinates, and its nearest reversed depth. Force visibility for any unsafe
   projection, including a near-plane crossing.

Each compute level reduces 2×2 samples to the farthest depth. Ceiling division
and clamping retain odd edge pixels. Levels alternate between two structured
buffers with six header words each. Memory is four bytes per reduced pixel
plus 48 bytes per frame slot. A query expands by one pixel, finds the first
level covering the rectangle with at most 2×2 taps, and requires every tap
to exceed the object's nearest depth by more than 0.00001. The tradeoff is
extra visible work for small objects behind large holes.

The design follows the conservative projection and depth tests in AMD's
[High Zombie Throughput in Modern Graphics](https://gpuopen.com/download/gdc-2019-agtd4-high-zombie-throughput-in-modern-graphics.pdf#page=60).
Measure prepass, pyramid and saved work together. See
[Briar](../../Examples/Engine.Forest/README.md) for the opt-in forest experiment.

Configure this directory as a standalone CMake project and run CTest to exercise
Vulkan and, on Windows, D3D12 with validation. The tests reuse each hierarchy
across five cuts at five resolutions, including 1×1 and tall, odd images.
They check exact visible samples in narrow openings, depth ties and near-plane
guards against the wall geometry. Software devices are permitted for tests.

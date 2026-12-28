# NGIN.Graphics.Backend.D3D12

Select this package on Windows and create a device with
`NGIN::Graphics::D3D12::CreateDevice` from
[`D3D12.hpp`](include/NGIN/Graphics/Backend/D3D12.hpp).
The [GPU culling example](../../Examples/Hello.Graphics/) uses the public
graphics and render graph APIs with the `--d3d12` switch.

## Runtime contract

- Use a Windows SDK with `ID3D12Device10` and `ID3D12GraphicsCommandList7`.
  The adapter must support feature level 12.0 and enhanced barriers.
  Hardware selection uses DXGI high-performance order. WARP is considered
  only with `DeviceDesc::allowSoftware` and must pass the same checks.
- Request validation before creating the first device in the process. This
  requires Windows Graphics Tools. Validation enables the D3D12 debug layer
  and requests DRED breadcrumbs and GPU page fault data where available.
  For a separate, slower [GPU-based validation](https://learn.microsoft.com/en-us/windows/win32/api/d3d12sdklayers/nf-d3d12sdklayers-id3d12debug1-setenablegpubasedvalidation)
  pass set `$env:NGIN_D3D12_GPU_VALIDATION = "1"` before launching a
  validation-enabled process. Both settings take effect on the first device.
  Run timing comparisons with validation off.
- Each role has a direct command queue and its own completion fence.
  Cross-queue waits use GPU-side queue waits. All three queues can record the
  full set of transitions. Driver scheduling determines actual overlap.
- Mesh dispatch requires the mesh shader tier and Shader Model 6.5.
  [Mesh pipelines](../../docs/guides/ngin-graphics.md#choose-a-geometry-path)
  use pipeline state streams and an independent 12-byte indirect signature.
  The provider checks mesh capability separately from the indexed baseline.
- [Inline triangle queries](../../docs/guides/ngin-graphics.md#trace-opaque-triangles)
  require DXR tier 1.1 and Shader Model 6.5. Compute reads the top-level
  structure through a root SRV. The build orders bottom-level writes and
  scratch reuse with an [enhanced barrier](https://microsoft.github.io/DirectX-Specs/d3d/D3D12EnhancedBarriers.html).
- Set `DeviceDesc::presentation` to create a Win32 swapchain. The host owns
  the HWND and supplies it in `NativeWindow::window`. Use the graphics
  queue, transition the acquired texture to `ColorAttachment` and finish in
  `Present`. Release the chain before recreating it with a new extent.
  The [Windows HDR experiment](../../docs/guides/ngin-graphics.md#windows-hdr-experiment)
  opts in to linear scRGB using an FP16 swapchain.
- Supply DXIL shaders with explicit HLSL register numbers in space 0.
  Structured buffers are root SRVs and UAVs. Sampled images, typed UAV
  textures and samplers use descriptor tables. The backend caps the total sampled
  texture count per layout at 4096 on binding tiers 2 and 3 and 128 on tier 1.
- Render HDR color to `RGBA16Float`. A `D32Float` depth texture supports
  conventional or reversed depth tests and later sampling as a single-channel
  float. Transition from `DepthWrite` to `FragmentRead` for pixel shaders
  or `ComputeRead` for compute shaders before sampling.
- For read-only depth testing select `DepthRead` and a read-only DSV.
  Up to eight render targets can blend independently. The provider
  initializes placed render targets before their first compute UAV write
  by discarding the corresponding subresource in render-target layout.
- `Budget()` queries the local DXGI memory segment. Use the availability flag
  before interpreting the reported bytes. `PipelineCache()` exports an opaque
  device-specific pipeline library if supported. Supply only trusted local
  cache bytes at startup and check `DeviceInfo::cacheRestored`. Always keep
  the original shaders available to rebuild rejected cache entries.

## Native checks

Run in a Visual Studio developer shell with an installed Windows SDK, DXC,
Windows Graphics Tools, a compatible adapter and an interactive desktop.

```powershell
cmake -S Packages/NGIN.Graphics.Backend.D3D12 -B build/d3d12-check -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_GRAPHICS_D3D12_BUILD_TESTS=ON
cmake --build build/d3d12-check
ctest --test-dir build/d3d12-check --output-on-failure
```

The descriptor test checks non-uniform array indexing, descriptor page
rollover, scissor output, reversed depth, HDR and depth readback,
cross-queue dependencies, resource retirement and pipeline library round
trips when supported. The presentation test exercises
a hidden HWND, rejects invalid acquisition and presentation, and recreates
the swapchain at a different extent.

# NGIN.Graphics.Backend.Vulkan

Select this package on Windows or Linux and call
`NGIN::Graphics::Vulkan::CreateDevice` from
[`Vulkan.hpp`](include/NGIN/Graphics/Backend/Vulkan.hpp).
The [graphics example](../../Examples/Hello.Graphics/) selects this provider
with `--vulkan`. Offscreen workloads need no window or display server.

## Device requirements

- Build against Vulkan headers that define `VK_EXT_swapchain_maintenance1`
  and a Vulkan loader. The SDK supplies both.
- The runtime requires Vulkan 1.3, dynamic rendering, synchronization2,
  maintenance4, timeline semaphores, counted multi-draw indirect and
  nonzero indirect first-instance support. Hardware devices take priority.
  Software adapters require `DeviceDesc::allowSoftware`.
- `DeviceDesc::validation` requires the Khronos validation layer. It enables
  synchronization validation and reports driver and layer diagnostics to
  standard error.
- The provider uses up to three queues from one graphics and compute
  family. Check `DeviceInfo::queues` for shared roles. Each physical queue
  has its own timeline. Cross-queue waits include the consumer stages and
  any image transitions leading to that use.
- On devices with `VK_EXT_mesh_shader`, the provider enables supported
  mesh and task stages and loads direct and counted indirect dispatch.
  Check [usable stage support and limits](../../docs/guides/ngin-graphics.md#choose-a-geometry-path)
  before selecting those shaders.
- [Inline triangle queries](../../docs/guides/ngin-graphics.md#trace-opaque-triangles)
  use `VK_KHR_ray_query`, `VK_KHR_acceleration_structure`, deferred host
  operations and buffer device addresses. Query builds use separate
  addressable memory pages. Check `DeviceInfo::rayQueries` before use.

## Shaders, resources and caching

Supply cooked SPIR-V with a `main` entry point. Set 0 uses each explicit
binding slot. Graphics pipelines read structured buffers in pre-raster
stages and textures and samplers in the fragment shader. Compute pipelines
use structured buffers, sampled images, typed storage images and samplers. Declare sampled depth
as `ComputeRead` for compute and `FragmentRead` for fragment use.
Check `DeviceInfo::maxSampledTextures` before using
non-uniform texture arrays. Every binding operation writes a fresh descriptor
set that remains valid until its command list retires.

The provider enables `shaderDemoteToHelperInvocation` when available.
If DXC emits that capability for fragment operations such as HLSL `clip`,
pipeline creation reports `Unsupported` on devices without the feature.

Use `RGBA16Float` for HDR rendering and `D32Float` for depth. Transition
depth from `DepthWrite` to `FragmentRead` before reading it in a later pass.
Use texture loads or nearest filtering for depth on portable shaders.
The framebuffer origin is top left. Clip-space Y points up.

The [attachment contract](../../docs/guides/ngin-graphics.md#render-to-several-attachments)
uses dynamic rendering. A read-only depth attachment uses the read-only
layout and `VK_ATTACHMENT_STORE_OP_NONE`. Use a separate pass to sample it.

When `VK_EXT_memory_budget` is available, `Budget()` sums the usage and
budget of all device-local heaps. Check `available` before using these values.
Persist the opaque bytes from `PipelineCache()` in trusted local storage and
supply them through `DeviceDesc::pipelineCache`. The provider checks size,
integrity, adapter and driver compatibility. Check `DeviceInfo::cacheRestored`
and retain cooked shaders so pipelines can be rebuilt after a cache miss.

## Presentation

Set `DeviceDesc::presentation` before device creation. Presentation
requires the platform surface extension, `VK_KHR_swapchain`,
`VK_EXT_surface_maintenance1` and `VK_EXT_swapchain_maintenance1`.
The host retains ownership of the window and display until its swapchain
and any outstanding recordings have been released.

| Window system | `NativeWindow::display` | `NativeWindow::window` |
| --- | --- | --- |
| Win32 | `HINSTANCE`, or null for the current process | `HWND` |
| XCB | `xcb_connection_t*` | `xcb_window_t` |
| Wayland | `wl_display*` | `wl_surface*` |

Install XCB headers when building for XCB. Pass native window handles as
`std::uintptr_t`. Acquire waits on the host for the returned image and
its previous presentation fence. An acquisition timeout allows a retry.
Use the graphics queue, transition from the acquired image's `initial`
access to `ColorAttachment`, then transition to `Present` and submit before
calling `Present()`. A binary semaphore and present fence per image track
presentation separately from rendering completion. Recreate the chain
after a resize or `SurfaceChanged`. Skip minimized windows with zero extent.
Presentation defaults to 8-bit RGBA or BGRA surfaces with sRGB nonlinear
color space. The [Windows HDR experiment](../../docs/guides/ngin-graphics.md#windows-hdr-experiment)
requires an active HDR monitor and a linear extended sRGB FP16 surface.
Disabling vsync prefers mailbox, then immediate, then FIFO.

## Native checks

Run from the repository root with a compatible Vulkan implementation and
the Khronos validation layer. The tests allow software adapters.

```sh
cmake -S Packages/NGIN.Graphics.Backend.Vulkan -B build/graphics-vk -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNGIN_GRAPHICS_VULKAN_BUILD_TESTS=ON
cmake --build build/graphics-vk
ctest --test-dir build/graphics-vk --output-on-failure
```

These checks cover failed creation, cache restoration and corruption,
pitched transfers, resource retirement, mapped allocation reuse,
HDR preservation, depth transitions and invalid shader input. Use
[Hello.Graphics](../../Examples/Hello.Graphics/) for the shader-driven
scene, material array and windowed presentation checks.

For window tests, check the `VK_LAYER_KHRONOS_validation` version in
`vulkaninfo --summary`. The [1.3.250.1 SDK layer](https://github.com/KhronosGroup/Vulkan-ValidationLayers/blob/sdk-1.3.250.1/layers/state_tracker/state_tracker.cpp#L4063-L4110)
tracks presentation waits without associating their [present fences](https://docs.vulkan.org/refpages/latest/refpages/source/VkSwapchainPresentFenceInfoKHR.html).
It can report `VUID-vkDestroySemaphore-semaphore-01137` at shutdown even
after a successful fence wait. Recheck with a recent validation layer
that [tracks those fences](https://github.com/KhronosGroup/Vulkan-ValidationLayers/blob/vulkan-sdk-1.4.313.0/layers/state_tracker/state_tracker.cpp#L3771-L3887).
To test a separate layer build, point `VK_LAYER_PATH` at the directory
containing its `VkLayer_khronos_validation.json` in the test shell, verify
the reported version and rerun with synchronization validation enabled.
Investigate any remaining errors.

The optional Wayland test opens a real window on the current Wayland
desktop. It requires the Wayland client development files, `wayland-scanner`
and the stable xdg-shell XML from `wayland-protocols`. Generated protocol
files stay in the build tree. These tools are only used by this test.

```sh
cmake -S Packages/NGIN.Graphics.Backend.Vulkan -B build/graphics-wayland -G Ninja -DNGIN_GRAPHICS_VULKAN_BUILD_WAYLAND_TEST=ON
cmake --build build/graphics-wayland
ctest --test-dir build/graphics-wayland -R Graphics.Vulkan.Wayland --output-on-failure
```

The check presents 24 frames, recreates the swapchain at a second extent,
exercises both vsync settings and rejects double acquisition and presentation.

# NGIN.UI.Renderer.Graphics

Use this adapter to draw an [NGIN.UI surface](../../docs/guides/ngin-ui-surfaces.md)
over a game frame or into a dedicated texture. The engine owns the graphics
device, window, command recorder, queue and presentation. The adapter needs
the [offline shader compiler](../NGIN.ShaderCompiler/) during the build.

Add `<Package Name="NGIN.UI.Renderer.Graphics" Version="0.1" />` under
`<Uses>`. Include `<NGIN/UI/Renderer/Graphics.hpp>` and create the renderer
once with `NGIN::UI::CreateGraphicsRenderer(device, targetFormat)`. Keep the
device alive through renderer destruction. Use the same renderer as the UI
texture backend for every packet submitted to it.

## Frame contract

1. Call `Surface::Update` using the host target's pixel size. Keep the returned
   frame alive through recording. The adapter consumes all borrowed spans
   synchronously.
2. Finish the scene rendering pass. Transition the target to
   `Graphics::Access::ColorAttachment` and record on the graphics queue.
   Call `renderer->Record(commands, target, frame->View())` to preserve the
   scene. For a dedicated target, `RecordOffscreen` accepts either clear or
   preserve. Both calls leave the target in `ColorAttachment`.
3. Perform the host's next transition and submit the list. Call
   `renderer->OnSubmitted()` once after a successful submission, before the
   next recording. The host can present immediately. Waiting for GPU completion
   is unnecessary for this acknowledgement.
4. Discard a failed or abandoned recording and skip `OnSubmitted()`. The next
   recording retries pending uploads. Serialize recording, texture edits and
   acknowledgement for each renderer.

Texture updates accept pitched rows and partial rectangles. The adapter keeps
a CPU copy and uploads a complete image on the next draw that uses an edited
texture. R8 textures supply glyph coverage. RGBA8 and BGRA8 textures carry
premultiplied color. The graphics device keeps referenced buffers and textures
alive until queued work retires. The inherited surface creation, standalone
rendering, presentation and idle-wait methods return `Unsupported`.

## Offscreen test

The focused test requires a Vulkan 1.3 driver and the validation layer. It
reads back pixels for clipping, coverage, filtering, updates and blending.
A missing backend reports a CTest skip.
The [Hello.Graphics window harness](../../Examples/Hello.Graphics/README.md#run-the-native-test-suite)
also runs this pixel check on D3D12 when the provider is selected.

```sh
cmake -S Packages/NGIN.UI.Renderer.Graphics -B build/ui-graphics-tests -G Ninja -DNGIN_UI_GRAPHICS_BUILD_TESTS=ON
cmake --build build/ui-graphics-tests --target NGINUIGraphicsTests
ctest --test-dir build/ui-graphics-tests --output-on-failure
```

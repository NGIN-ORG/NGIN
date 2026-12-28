# NGIN.Graphics.Backend.OpenGL

This optional Linux provider runs the NGIN.Graphics command interface on a
GLX OpenGL 4.6 core context. A working X11 or XWayland display is required,
including for offscreen use. The provider links system OpenGL, Xlib and XCB
and uses NGIN.Base Foundation privately for recorded commands. The portable
graphics library keeps its standalone dependency contract.

Select the package in the Linux product and include
[`OpenGL.hpp`](include/NGIN/Graphics/Backend/OpenGL.hpp). Request the
[GLSL shader bundle](../NGIN.ShaderCompiler/README.md#optional-opengl-shaders).
The driver compiles and links GLSL when creating pipelines. Device pipeline
cache import and export are unsupported. The application owns driver
selection and supplies XCB windows on the same display with the root visual.
See [Briar](../../Examples/Engine.Forest/README.md#check-the-renderer-in-wsl)
for WSL settings.

## Execution

- Keep one device per render thread. Create, submit, wait, collect, present
  and release on that thread. Separate CPU recorders can run on workers.
  Keep the final reference to each native object on the render thread.
- All queue roles share one GL stream. Submission replays recorded commands
  and inserts a sync object per queue point. Acquire reuses the chain's
  color texture. Presentation flips it into the GLX back buffer. Swap
  interval requests depend on GLX swap control and compositor policy.
- Attachments use top-left row zero and zero-to-one depth. The provider
  supports the portable image formats, including HDR and reversed depth.
  Pitched transfers are limited to signed 32-bit byte counts.
- Bind structured buffers at their declared slots. Texture arrays consume
  consecutive units starting at the declared slot. A pipeline can use one
  sampler shared across its images. Use nearest for unfiltered loads.
- Storage textures bind to image units by slot. Keep each slot below
  `maxStorageTextures`. The GL thread replays typed image barriers,
  per-index blend enables and framebuffer invalidations in command order.
- Software detection checks common Mesa, SwiftShader and Windows software
  renderer names. Unknown driver strings may require manual verification.

## Counted indirect draws

On Mesa D3D12 in WSL, indirect draws using the system vertex ID produced
incomplete geometry during validation. For vertex pulling use an unsigned
`NGIN_VERTEX_ID` input with a location matching the structured vertex
buffer's slot. For example, a buffer at `t1` uses the following input.

```hlsl
#ifdef NGIN_OPENGL
Surface main([[vk::location(1)]] uint id : NGIN_VERTEX_ID)
#else
Surface main(uint id : SV_VertexID)
#endif
```

For instancing, use `NGIN_INSTANCE_ID` at a second location with a matching
structured buffer. See the [quad visibility fixture](../../Examples/Hello.Graphics/shaders/Scene.vs.hlsl).
The provider binds a shared sequence of 32-bit indices at these attributes
with separate vertex and instance rates. It grows to the largest referenced
element count. Each index including its base offset must fit in the
corresponding buffer. The compute shader still writes
the compact draw arguments and count directly on the GPU. Native Vulkan and
D3D12 continue to use system values. On Mesa D3D12, the provider rejects
counted draws with GLSL references to vertex ID, base vertex, base instance
or draw ID. Direct draws can still use them.

## Native checks

On a desktop with the required GL version, run from the workspace root.

```sh
cmake -S Packages/NGIN.Graphics.Backend.OpenGL -B build/gl -G Ninja -DNGIN_GRAPHICS_OPENGL_BUILD_TESTS=ON
cmake --build build/gl
ctest --test-dir build/gl --output-on-failure
```

These tests check pitched transfers, retirement, render-thread ownership,
worker recording and preserved HDR values. Briar adds end-to-end rendering,
counted draw comparisons, window presentation and frame timing.

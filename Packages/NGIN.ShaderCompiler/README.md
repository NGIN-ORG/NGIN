# NGIN.ShaderCompiler

The host tool invokes DXC at build time and emits one C++ source containing
aligned shader bytecode and reflected bindings. Linux targets get SPIR-V for
Vulkan 1.3. Windows targets get both SPIR-V and signed DXIL. Applications link
the generated source and use the header-only `Bundle` export.

## Authoring

[Hello.Graphics](../../Examples/Hello.Graphics/) uses the following manifest
sections. Include any shared HLSL headers in the generator inputs so changes to
them invalidate the action. Remove the second file pattern for projects with
no headers.

```xml
<Uses>
  <Package Name="NGIN.ShaderCompiler" Version="0.1">
    <Library Name="Bundle" />
  </Package>
</Uses>
<Generate Using="NGIN.ShaderCompiler/CompileShaders" Version="0.1">
  <File Include="shaders/**/*.hlsl" />
  <File Include="shaders/**/*.hlsli" />
</Generate>
```

Use `Name.vs.hlsl`, `Name.ps.hlsl` or `Name.cs.hlsl` for Shader Model 6.0.
Mesh (`Name.ms.hlsl`) and amplification (`Name.as.hlsl`) stages use Shader
Model 6.5. Vulkan variants request the EXT mesh execution models.
[SPV_EXT_mesh_shader](https://github.khronos.org/SPIRV-Registry/extensions/EXT/SPV_EXT_mesh_shader.html).
For [inline compute ray queries](../../docs/guides/ngin-graphics.md#trace-opaque-triangles)
use `Name.ray.cs.hlsl`. This selects Shader Model 6.5, requests
`SPV_KHR_ray_query` for Vulkan and exports `Name.ray.cs`. Reflection
distinguishes acceleration structures from other resources at a `t` register.
Every stage uses `main`, HLSL 2021, row-major matrices, optimization level
3 and warnings as errors. Stage names must be unique across directories.
The host records the DXC executable digest and version, options, source,
transitive includes and bytecode in each variant's build fingerprint.

Use `<NGIN/ShaderCompiler/Bundle.hpp>` to enumerate `NGIN::ShaderCompiler::Shaders()`
or call `FindShader("Scene.vs", Format::SpirV)`. Missing variants return an
empty span. The bytecode and metadata are valid for the life of the module.

For products that also consume `NGIN.Graphics`, include
`<NGIN/ShaderCompiler/Graphics.hpp>` and check
`NGIN::ShaderCompiler::ValidatePipeline(desc, device.Info().api)` before
creating a pipeline. The check matches the exact stage bytecode, register
space zero, slot, resource kind, structured stride, fixed descriptor count,
typed storage image shape, fragment output locations and supported stage
visibility. Reflection reads DXC's compiled listings. Rebuild generated
bundles after updating the compiler to include the new metadata. Struct
member offsets, vertex-to-fragment interfaces and hardware resource
limits remain outside this check.

For masked depth, use a pixel shader without color outputs, set
`PipelineDesc::maskedDepth`, choose `Format::NoColor` and enable depth.
This keeps per-fragment coverage tests such as `clip` in the shadow pass.

Compute shaders can use `RWTexture2D<float>` or `RWTexture2D<float4>`.
Set `BindingLayout::type` to `StorageTexture` and `storageFormat` to
`R32Float` or `RGBA32Float`, respectively. The compiler compares SPIR-V
image format to the scalar or vector type in DXIL metadata. The
[texture fixture](../../Examples/Hello.Graphics/tests/Texture.cpp)
checks both accepted and rejected layouts.

## Optional OpenGL shaders

For Linux targets, add `<Option Name="OpenGL" Value="true" />` next to the
`File` entries inside `Generate` to include GLSL 4.60 alongside SPIR-V.
Windows targets retain the usual SPIR-V and DXIL pair. Native CMake builds
can request the Linux pair with `ngin_compile_shaders(target OPENGL ...)`.
The equivalent compiler option is `--target spirv-glsl`. Mesh, task and
inline query inputs in a mixed bundle produce SPIR-V only. Include a
vertex shader for the OpenGL indexed path and a separate compute fallback
when needed.

This option requires the `spirv-cross` host executable. Set the CMake cache
path `NGIN_SPIRV_CROSS` when it is outside the SDK and system path. The
tool converts a separate Vulkan 1.2 intermediate so HLSL `clip` translates
to desktop GLSL `discard`. The generator checks that its reflected bindings
match the Vulkan 1.3 variant. Each GLSL fingerprint includes the converter
digest, its options and the generated source.

The generator defines `NGIN_OPENGL=1` for the GLSL intermediate. Use it for
stage input differences such as the [OpenGL vertex ID stream](../NGIN.Graphics.Backend.OpenGL/README.md).
Keep descriptor layouts identical across variants.

Use `FindShader(name, FormatFor(device.Info().api))` to retrieve a stage.
`Format::Glsl` contains source text with an explicit length. Pass that length
to OpenGL when compiling the program. Combined samplers use their texture
slots, so use one sampler state across sampled images in a pipeline.

## SDK and package builds

Set `NGIN_DXC_SPIRV` to a DXC with SPIR-V support if the Vulkan SDK or the
system path does not provide one. On Windows, `NGIN_DXC_DXIL` selects a DXC
with the DXIL validator installed. The default search prefers the Vulkan SDK
for SPIR-V and the Windows SDK for DXIL. Both are CMake cache paths.

Native package integrations can call
`ngin_compile_shaders(target BUNDLE UIShaders shaders/Overlay.vs.hlsl ...)`.
Use a unique PascalCase bundle function per linked library. Declare it in
`NGIN::ShaderCompiler` with the same signature as `Shaders()` and pass its
result as the optional third argument to `FindShader` and `ValidatePipeline`.
The helper writes a depfile for DXC's actual includes. See
[the UI renderer](../NGIN.UI.Renderer.Graphics/) for a complete use.

Run the package tests from the workspace root with a native C++23 toolchain.

```sh
cmake -S Packages/NGIN.ShaderCompiler -B build/shader-tests -G Ninja
cmake --build build/shader-tests
ctest --test-dir build/shader-tests --output-on-failure
```

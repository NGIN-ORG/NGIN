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

Name stages `Name.vs.hlsl`, `Name.ps.hlsl` or `Name.cs.hlsl`. Every stage
uses `main`, Shader Model 6.0, HLSL 2021, row-major matrices, optimization level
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
space zero, slot, resource kind, structured stride, fixed descriptor count
and supported stage visibility. Reflection reads DXC's compiled listings.
It covers descriptor layouts. It does not check struct member offsets,
vertex-to-fragment interfaces or hardware resource limits.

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
cmake --build build/shader-tests --target NGINShaderBundleTests NGINShaderGraphicsTests
ctest --test-dir build/shader-tests --output-on-failure
```

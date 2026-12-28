# Rebuild a shader during development

Select the optional `Live` library of `NGIN.ShaderCompiler` in the tool
that owns the preview. Shipping applications can keep selecting only the
default `Bundle` library. No compiler runs when consuming bundled shaders.

```xml
<Package Name="NGIN.ShaderCompiler" Version="0.1">
  <Library Name="Live" />
</Package>
```

[Live.hpp](../../Packages/NGIN.ShaderCompiler/include/NGIN/ShaderCompiler/Live.hpp)
takes an absolute path to a trusted HLSL stage and a single target format.
It starts the first build on a worker and checks the source and the last
successful build's transitive includes for timestamp changes every 250 ms.
`Reload()` forces another build, for example after fixing an include
missing from the first attempt. Only the newest request is published.
Destroying the watcher joins the worker, including an active compiler run.

```cpp
namespace S = NGIN::ShaderCompiler;
S::Live lighting(absolutePath, S::FormatFor(device.Info().api));
std::shared_ptr<const S::Shader> current;

// Call in the frame loop. TryInstall must create and validate a replacement
// pipeline before retiring the previous one.
if (auto edit = lighting.Poll())
{
    if (!edit->shader) Report(edit->diagnostic);
    else if (TryInstall(*edit->shader)) current = edit->shader;
}
```

Include `NGIN/ShaderCompiler/Graphics.hpp` for `FormatFor` and pipeline
validation. Retaining a revision's shared shader keeps its bytecode and
reflected binding names alive independently of the watcher. Failed
compilation provides a diagnostic. Incompatible resources or output
attachments must also leave the previous pipeline intact.

The same [DXC](https://github.com/microsoft/DirectXShaderCompiler)
executables, flags, reflection and dependency tracing serve live builds
and the offline generator. Live builds use private temporary files.
Use a developer machine with the configured compiler paths available.
Only point the compiler at projects and includes you trust.

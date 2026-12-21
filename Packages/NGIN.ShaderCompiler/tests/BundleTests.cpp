#include <NGIN/ShaderCompiler/Bundle.hpp>

#include <algorithm>
#include <cstring>
#include <iostream>

auto main() -> int
{
    using namespace NGIN::ShaderCompiler;
    if (!FindShader("missing", Format::SpirV).empty()) return 1;
    const auto shaders = Shaders();
#ifdef _WIN32
    if (shaders.size() != 4) return 2;
#else
    if (shaders.size() != 2) return 2;
#endif
    for (const auto& shader : shaders)
    {
        const auto code = FindShader(shader.name, shader.format);
        const bool vulkan = shader.format == Format::SpirV;
        if (code.size() < 20 || std::memcmp(code.data(), vulkan ? "\x03\x02\x23\x07" : "DXBC", 4) != 0 ||
            !shader.buildFingerprint || reinterpret_cast<std::uintptr_t>(code.data()) % 4 != 0)
            return 3;
        if (shader.name == "Color.ps")
        {
            if (!shader.bindings.empty()) return 4;
            continue;
        }
        if (shader.name != "Copy.cs" || shader.bindings.size() != 3) return 5;
        const auto has = [&](std::string_view name, BindingKind kind, std::uint32_t slot)
        {
            return std::ranges::any_of(shader.bindings, [&](const auto& resource)
            {
                return resource.name == name && resource.kind == kind && resource.space == 0 &&
                       resource.count == 1 && resource.stride == (name == "Grid" ? 0u : 16u) &&
                       resource.slot == (vulkan ? slot : 0);
            });
        };
        if (!has("Grid", BindingKind::ConstantBuffer, 3) ||
            !has("sourceValues", BindingKind::ShaderResource, 1) ||
            !has("resultValues", BindingKind::UnorderedAccess, 2))
            return 6;
    }
    std::cout << "Checked " << shaders.size() << " offline shader variants\n";
}

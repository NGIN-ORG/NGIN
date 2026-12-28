#include <NGIN/Renderer/ThreeD.hpp>
#include <NGIN/Renderer/Detail/Cooked.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <algorithm>

namespace NGIN::ShaderCompiler
{
    auto RendererThreeDShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer
{
    auto Create3D(Graphics::Device& device, Graphics::CommandRecorder& uploads, Graphics::Format format,
                  const Assets::PackView& pack, std::span<const Assets::AssetId> meshes)
        -> Graphics::Result<std::unique_ptr<Pipeline>>
    {
        const auto shaders = ShaderCompiler::RendererThreeDShaders();
        const auto backend = ShaderCompiler::FormatFor(device.Info().api);
        const bool surface = std::ranges::any_of(meshes, [&](Assets::AssetId id)
        {
            const auto mesh = pack.Mesh(id);
            return mesh && mesh->material.shading != Assets::MaterialTemplate::Palette;
        });
        for (const auto& fragment : shaders)
            if (fragment.name == (surface ? "Surface.ps" : "ThreeD.ps") && fragment.format == backend)
                return Create3DWithFragment(device, uploads, format, pack, meshes, fragment);
        return std::unexpected(Graphics::Error{Graphics::ErrorCode::Unsupported, "Missing 3D lighting shader"});
    }

    auto Create3DWithFragment(Graphics::Device& device, Graphics::CommandRecorder& uploads, Graphics::Format format,
                              const Assets::PackView& pack, std::span<const Assets::AssetId> meshes,
                              const ShaderCompiler::Shader& fragment)
        -> Graphics::Result<std::unique_ptr<Pipeline>>
    {
        const auto shaders = ShaderCompiler::RendererThreeDShaders();
        const auto backend = ShaderCompiler::FormatFor(device.Info().api);
        if (fragment.format != backend || !fragment.name.ends_with(".ps") || fragment.bytecode.empty())
            return std::unexpected(Graphics::Error{Graphics::ErrorCode::InvalidArgument, "Invalid 3D fragment variant"});
        std::vector<ShaderCompiler::Shader> variants{fragment};
        const bool surface = std::ranges::any_of(fragment.bindings, [](const ShaderCompiler::Binding& b)
        {
            return b.slot == 5 && b.texture2D;
        });
        const auto vertex = surface ? "Surface.vs" : "ThreeD.vs";
        for (const auto& s : shaders)
            if (s.name == vertex && s.format == backend) variants.push_back(s);
        Graphics::PipelineDesc desc{};
        desc.label = "NGIN.Renderer.3D";
        desc.vertex = ShaderCompiler::FindShader(vertex, backend, shaders);
        desc.fragment = fragment.bytecode;
        desc.bindings = Detail::CookedBindings;
        if (surface) desc.bindings = Detail::SurfaceBindings;
        desc.colorFormat = format;
        desc.depth = Graphics::DepthMode::GreaterEqual;
        if (auto result = ShaderCompiler::ValidatePipeline(desc, device.Info().api, variants); !result)
            return std::unexpected(result.error());

        Graphics::Rendering rendering{};
        rendering.clearColor = {.61f, .79f, .88f, 1.f};
        rendering.clearDepth = 0.f;
        return Detail::CreateCooked(device, uploads, desc, rendering, pack, meshes, surface);
    }
}

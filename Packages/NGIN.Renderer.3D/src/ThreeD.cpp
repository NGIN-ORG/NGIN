#include <NGIN/Renderer/ThreeD.hpp>
#include <NGIN/Renderer/Detail/Cooked.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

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
        Graphics::PipelineDesc desc{};
        desc.label = "NGIN.Renderer.3D";
        desc.vertex = ShaderCompiler::FindShader("ThreeD.vs", backend, shaders);
        desc.fragment = ShaderCompiler::FindShader("ThreeD.ps", backend, shaders);
        desc.bindings = Detail::CookedBindings;
        desc.colorFormat = format;
        desc.depth = Graphics::DepthMode::GreaterEqual;
        if (auto result = ShaderCompiler::ValidatePipeline(desc, device.Info().api, shaders); !result)
            return std::unexpected(result.error());

        Graphics::Rendering rendering{};
        rendering.clearColor = {.61f, .79f, .88f, 1.f};
        rendering.clearDepth = 0.f;
        return Detail::CreateCooked(device, uploads, desc, rendering, pack, meshes);
    }
}

#include <NGIN/Renderer/TwoD.hpp>
#include <NGIN/Renderer/Detail/Cooked.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>

namespace NGIN::ShaderCompiler
{
    auto RendererTwoDShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer
{
    auto Create2D(Graphics::Device& device, Graphics::CommandRecorder& uploads, Graphics::Format format,
                  const Assets::PackView& pack, std::span<const Assets::AssetId> meshes)
        -> Graphics::Result<std::unique_ptr<Pipeline>>
    {
        const auto shaders = ShaderCompiler::RendererTwoDShaders();
        const auto backend = ShaderCompiler::FormatFor(device.Info().api);
        Graphics::PipelineDesc desc{};
        desc.label = "NGIN.Renderer.2D";
        desc.vertex = ShaderCompiler::FindShader("TwoD.vs", backend, shaders);
        desc.fragment = ShaderCompiler::FindShader("TwoD.ps", backend, shaders);
        desc.bindings = Detail::CookedBindings;
        desc.colorFormat = format;
        desc.premultipliedAlpha = true;
        if (auto result = ShaderCompiler::ValidatePipeline(desc, device.Info().api, shaders); !result)
            return std::unexpected(result.error());

        Graphics::Rendering rendering{};
        rendering.clearColor = {.055f, .09f, .15f, 1.f};
        return Detail::CreateCooked(device, uploads, desc, rendering, pack, meshes);
    }
}

#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <array>

auto main() -> int
{
    using namespace NGIN::ShaderCompiler;
    namespace G = NGIN::Graphics;
    constexpr auto api = G::Api::OpenGL;
    static_assert(FormatFor(api) == Format::Glsl);
    if (Shaders().size() != 6) return 1;
    for (const auto& shader : Shaders())
    {
        if (shader.format != Format::Glsl) continue;
        const auto code = shader.bytecode;
        const std::string_view text(reinterpret_cast<const char*>(code.data()), code.size());
        if (!text.starts_with("#version 460") || text.contains('\0') || !shader.buildFingerprint)
            return 2;
        if (shader.name == "Masked.ps" && (!text.contains("binding = 2") || !text.contains("discard")))
            return 3;
    }

    const std::array layout{G::BindingLayout{0, G::BindingType::ReadBuffer, 16},
                            G::BindingLayout{2, G::BindingType::SampledTexture},
                            G::BindingLayout{3, G::BindingType::Sampler}};
    G::PipelineDesc desc{.vertex = FindShader("Position.vs", Format::Glsl),
                         .fragment = FindShader("Masked.ps", Format::Glsl),
                         .bindings = layout};
    if (!ValidatePipeline(desc, api) || ValidatePipeline(desc, G::Api::Vulkan)) return 4;
    desc.fragment = FindShader("Masked.ps", Format::SpirV);
    if (ValidatePipeline(desc, api)) return 5;
    desc.vertex = FindShader("Position.vs", Format::SpirV);
    if (!ValidatePipeline(desc, G::Api::Vulkan)) return 6;

    const std::array buffers{G::BindingLayout{0, G::BindingType::ReadBuffer, 4},
                             G::BindingLayout{1, G::BindingType::WriteBuffer, 4}};
    desc = {.compute = FindShader("Increment.cs", Format::Glsl), .bindings = buffers};
    if (!ValidatePipeline(desc, api)) return 7;
    desc.bindings = std::span(buffers).first(1);
    if (ValidatePipeline(desc, api)) return 8;
    return 0;
}

#include <NGIN/ShaderCompiler/Graphics.hpp>

#include <array>
#include <iostream>

namespace
{
    using namespace NGIN::ShaderCompiler;
    namespace G = NGIN::Graphics;

    auto Check(Format format, G::Api api) -> bool
    {
        std::array layout{G::BindingLayout{0, G::BindingType::ReadBuffer, 16},
                          G::BindingLayout{2, G::BindingType::SampledTexture, 0, 4096}};
        G::PipelineDesc desc{};
        desc.vertex = FindShader("Position.vs", format);
        desc.fragment = FindShader("Large.ps", format);
        desc.bindings = layout;
        if (auto result = ValidatePipeline(desc, api); !result)
        {
            std::cerr << result.error().message << '\n';
            return false;
        }
        auto depth = desc;
        depth.fragment = {};
        depth.colorFormat = G::Format::NoColor;
        depth.bindings = std::span(layout).first(1);
        if (ValidatePipeline(depth, api)) return false;
        depth.depth = G::DepthMode::LessEqual;
        if (!ValidatePipeline(depth, api)) return false;
        depth.fragment = desc.fragment;
        if (ValidatePipeline(depth, api)) return false;
        auto bad = layout;
        desc.bindings = bad;
        bad[1].count = 4095;
        if (ValidatePipeline(desc, api)) return false;
        bad = layout;
        bad[0].stride = 12;
        if (ValidatePipeline(desc, api)) return false;
        bad = layout;
        bad[0].type = G::BindingType::WriteBuffer;
        if (ValidatePipeline(desc, api)) return false;
        bad = layout;
        bad[0].slot = 1;
        if (ValidatePipeline(desc, api)) return false;
        desc.bindings = layout;
        std::swap(desc.vertex, desc.fragment);
        if (ValidatePipeline(desc, api)) return false;
        std::swap(desc.vertex, desc.fragment);
        desc.vertex = desc.vertex.subspan(4);
        if (ValidatePipeline(desc, api)) return false;

        desc = {};
        desc.compute = FindShader("Increment.cs", format);
        layout = {G::BindingLayout{0, G::BindingType::ReadBuffer, 4},
                  G::BindingLayout{1, G::BindingType::WriteBuffer, 4}};
        desc.bindings = layout;
        if (!ValidatePipeline(desc, api)) return false;
        layout[1].type = G::BindingType::ReadBuffer;
        if (ValidatePipeline(desc, api)) return false;
        layout[1].type = G::BindingType::WriteBuffer;
        desc.bindings = std::span(layout).subspan(1);
        if (ValidatePipeline(desc, api)) return false;
        desc.bindings = layout;
        desc.vertex = FindShader("Position.vs", format);
        return !ValidatePipeline(desc, api);
    }
}

auto main() -> int
{
    if (!Check(Format::SpirV, G::Api::Vulkan)) return 1;
#ifdef _WIN32
    if (!Check(Format::Dxil, G::Api::D3D12)) return 2;
#endif
    return 0;
}

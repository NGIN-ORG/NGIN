#include <NGIN/Renderer/Visibility.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <array>

namespace NGIN::ShaderCompiler
{
    auto VisibilityShaders() noexcept -> std::span<const Shader>;
}

namespace NGIN::Renderer
{
    using namespace Graphics;
    namespace RG = RenderGraph;
    namespace SC = ShaderCompiler;

    DepthPyramid::~DepthPyramid()
    {
        if (even.device) (void)m_device.Destroy(even);
        if (odd.device) (void)m_device.Destroy(odd);
        if (m_seed.device) (void)m_device.Destroy(m_seed);
        if (m_reduce.device) (void)m_device.Destroy(m_reduce);
    }

    auto DepthPyramid::Create(Device& device, std::uint32_t width, std::uint32_t height)
        -> Result<std::unique_ptr<DepthPyramid>>
    {
        if (!width || !height || width > 16384 || height > 16384)
            return std::unexpected(Error{ErrorCode::InvalidArgument, "Depth extents must be in [1, 16384]"});
        auto result = std::unique_ptr<DepthPyramid>(new DepthPyramid(device));
        result->m_width = width;
        result->m_height = height;
        std::uint64_t words[2]{6, 6};
        do
        {
            width = (width + 1) / 2;
            height = (height + 1) / 2;
            words[result->m_levels++ % 2] += width * height;
        } while (width > 1 || height > 1 || result->m_levels < 2);

        result->m_bytes = 4 * (words[0] + words[1]);
        auto a = device.CreateBuffer({4 * words[0], Memory::Device, "Even depth levels"});
        if (!a) return std::unexpected(a.error());
        result->even = *a;
        auto b = device.CreateBuffer({4 * words[1], Memory::Device, "Odd depth levels"});
        if (!b) return std::unexpected(b.error());
        result->odd = *b;

        const auto shaders = SC::VisibilityShaders();
        const auto api = device.Info().api;
        for (const bool first : {true, false})
        {
            const std::array layout{first ? BindingLayout{0, BindingType::SampledTexture}
                                          : BindingLayout{0, BindingType::ReadBuffer, 4},
                                    BindingLayout{1, BindingType::WriteBuffer, 4}};
            PipelineDesc desc{};
            desc.label = first ? "Seed Hi-Z" : "Reduce Hi-Z";
            desc.bindings = layout;
            desc.compute = SC::FindShader(first ? "Seed.cs" : "Reduce.cs", SC::FormatFor(api), shaders);
            if (auto check = SC::ValidatePipeline(desc, api, shaders); !check)
                return std::unexpected(check.error());
            auto pipeline = device.CreatePipeline(desc);
            if (!pipeline) return std::unexpected(pipeline.error());
            (first ? result->m_seed : result->m_reduce) = *pipeline;
        }
        return result;
    }

    auto DepthPyramid::AddPasses(RG::Graph& graph, Texture depth, Access initial) const -> Result<void>
    {
        const auto desc = graph.Describe(depth);
        if (!desc || desc->format != Format::D32Float || desc->width != m_width || desc->height != m_height)
            return std::unexpected(Error{ErrorCode::InvalidArgument, "Expected matching graph-local D32 depth"});
        if (initial != Access::Undefined && initial != Access::ComputeRead)
            return std::unexpected(Error{ErrorCode::InvalidArgument, "Invalid Hi-Z initial state"});
        if (auto r = graph.Import(even, initial); !r) return r;
        if (auto r = graph.Import(odd, initial); !r) return r;
        auto width = m_width, height = m_height;
        for (std::uint32_t level = 0; level < m_levels; ++level)
        {
            width = (width + 1) / 2;
            height = (height + 1) / 2;
            const auto dst = level % 2 ? odd : even;
            const auto src = level % 2 ? even : odd;
            const auto pipeline = level ? m_reduce : m_seed;
            const auto read = level ? RG::ResourceUse{src, Access::ComputeRead}
                                    : RG::ResourceUse{depth, Access::ComputeRead};
            graph.Add({"Hi-Z " + std::to_string(level), Queue::Compute,
                       {read, {dst, Access::ComputeWrite, level >= 2}},
                       [=](CommandRecorder& cmd, const RG::Resources& resources) -> Result<void> {
                           const std::array bindings{level ? Binding{src} : Binding{resources[depth]}, Binding{dst}};
                           if (auto bound = cmd.Bind(pipeline, bindings); !bound) return bound;
                           return cmd.Dispatch((width + 7) / 8, (height + 7) / 8);
                       }});
        }
        return {};
    }
}

#pragma once

#include <NGIN/RenderGraph/RenderGraph.hpp>

namespace NGIN::Renderer
{
    /// One frame slot's hierarchy. Keep alive through recording. Wait for all prior
    /// consumers of the slot before reusing it. The device must outlive the slot.
    class DepthPyramid final
    {
    public:
        [[nodiscard]] static auto Create(Graphics::Device&, std::uint32_t width, std::uint32_t height)
            -> Graphics::Result<std::unique_ptr<DepthPyramid>>;
        DepthPyramid(const DepthPyramid&) = delete;
        auto operator=(const DepthPyramid&) -> DepthPyramid& = delete;
        ~DepthPyramid();

        /// Pass a graph-local D32Float depth target cleared to zero and written
        /// this frame. Import both chains, then append one compute pass per level.
        [[nodiscard]] auto AddPasses(RenderGraph::Graph&, Graphics::Texture depth,
                                     Graphics::Access initial = Graphics::Access::Undefined) const
            -> Graphics::Result<void>;
        [[nodiscard]] auto Bytes() const -> std::uint64_t { return m_bytes; }

        /// Declare both chains as ComputeRead in the visibility pass. Level zero
        /// covers 2x2 pixels in 'even', level one covers 4x4 in 'odd', and so on.
        Graphics::Buffer even{}, odd{};

    private:
        explicit DepthPyramid(Graphics::Device& device) : m_device(device) {}
        Graphics::Device& m_device;
        Graphics::Pipeline m_seed{}, m_reduce{};
        std::uint32_t m_width{}, m_height{}, m_levels{};
        std::uint64_t m_bytes{};
    };
}

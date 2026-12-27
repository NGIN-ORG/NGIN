#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Math/AffineMatrix.hpp>
#include <NGIN/RenderGraph/RenderGraph.hpp>

namespace NGIN::Renderer
{
    struct Instance
    {
        UInt64 id{};
        Assets::AssetId mesh{};
        Math::AffineMatrix3F transform{}; // local to camera-relative world
    };

    struct Target
    {
        Graphics::Texture color;
        UInt32 width, height;
        bool preserve{}; // Load prior color contents. Scene depth always starts clear.
    };

    /// Borrow the graphics device until the last pipeline, graph and plan are released.
    class Pipeline
    {
    public:
        virtual ~Pipeline() = default;

        /// Call once per pipeline per graph with an imported or graph-local color target.
        /// Snapshots the input immediately. Output remains in ColorAttachment access.
        [[nodiscard]] virtual auto AddPasses(RenderGraph::Graph&, Target, const Math::Matrix4F& viewProjection,
                                             std::span<const Instance>) const -> Graphics::Result<void> = 0;
    };
}

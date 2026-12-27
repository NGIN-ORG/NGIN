#pragma once

#include <NGIN/Assets/Pack.hpp>
#include <NGIN/Math/AffineMatrix.hpp>
#include <NGIN/RenderGraph/RenderGraph.hpp>

namespace NGIN::Renderer
{
    /// Straight tint and opacity in [0,1]. White leaves the sampled color unchanged.
    struct Material
    {
        F32 red{1}, green{1}, blue{1}, opacity{1};
        auto operator==(const Material&) const -> bool = default;
    };

    struct Instance
    {
        UInt64 id{};
        Assets::AssetId mesh{};
        Math::AffineMatrix3F transform{}; // local to camera-relative world
        Material material{};
    };

    struct Target
    {
        Graphics::Texture color;
        UInt32 width, height;
        bool preserve{}; // Load prior color contents. Scene depth always starts clear.
        std::optional<Graphics::Format> format{}; // Imported color descriptor, if available.
    };

    struct View
    {
        Target target;
        Math::Matrix4F viewProjection;
        std::span<const Instance> instances;
        std::string_view name{};
    };

    /// Work enqueued before graph culling. Excludes resident geometry and textures.
    struct Workload
    {
        UInt64 views{}, instances{}, draws{}, uploadBytes{};
    };

    /// Borrow the graphics device until the last pipeline, graph and plan are released.
    class Pipeline
    {
    public:
        virtual ~Pipeline() = default;

        /// Call once per pipeline per graph. Each view snapshots its instances and
        /// camera immediately and owns its depth attachment. Outputs remain in
        /// ColorAttachment access. The caller owns submission and temporal history.
        [[nodiscard]] virtual auto AddViews(RenderGraph::Graph&, std::span<const View>) const
            -> Graphics::Result<Workload> = 0;

        [[nodiscard]] auto AddPasses(RenderGraph::Graph& graph, Target target, const Math::Matrix4F& camera,
                                     std::span<const Instance> instances) const -> Graphics::Result<void>
        {
            const View view{target, camera, instances};
            if (auto result = AddViews(graph, {&view, 1}); !result) return std::unexpected(result.error());
            return {};
        }
    };
}

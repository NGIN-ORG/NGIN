#pragma once

#include <NGIN/Renderer/Pipeline.hpp>
#include <NGIN/Containers/Vector.hpp>

namespace NGIN::Renderer
{
    struct MeshletSettings
    {
        F32 errorPixels{1.f};
        F32 hysteresis{.125f}; // Fraction of the pixel threshold, in [0,1).
        bool culling{true};
        bool resetHistory{};
        bool showLevels{};
        bool inspect{};
        /// Optional frozen world-to-clip matrix for frustum tests only.
        /// Use the same camera-relative origin as the current transforms.
        std::optional<Math::Matrix4F> cullingProjection{};
        bool overdraw{}; // Depth disabled, one premultiplied amber layer per covered fragment.
        /// Reuse an initialized graph-local D32 texture alongside preserved color.
        /// An empty handle requests a fresh depth attachment.
        Graphics::Texture sharedDepth{};
    };

    struct MeshletChoice
    {
        UInt64 instance;
        UInt32 meshlet, level;
        bool visible;
    };

    struct MeshletReport
    {
        UInt32 draws{};
        UInt64 uploadBytes{}; // Per-frame GPU copies for view, transforms and counter resets.
        Containers::Vector<MeshletChoice> choices; // Input instance order, then meshlet index.
    };

    class MeshletReadback
    {
    public:
        virtual ~MeshletReadback() = default;
        /// Call after waiting for the frame. Never required for drawing.
        [[nodiscard]] virtual auto Read() const -> Graphics::Result<MeshletReport> = 0;
    };

    /// One mesh per pipeline, with GPU history belonging to one camera.
    /// Submit frames in order on the graphics queue. The device must outlive
    /// the pipeline, plans and readbacks. Snapshot inputs can expire on return.
    class MeshletPipeline
    {
    public:
        virtual ~MeshletPipeline() = default;
        /// Returns a null readback unless inspect is requested. Draw decisions
        /// stay on the GPU. Use a distinct pipeline for an independent camera.
        [[nodiscard]] virtual auto AddPasses(RenderGraph::Graph&, Target, const Math::Matrix4F& viewProjection,
                                             std::span<const Instance>, MeshletSettings = {}) const
            -> Graphics::Result<std::shared_ptr<MeshletReadback>> = 0;
    };

    /// Upload a validated meshlet sidecar, or build one partition from the
    /// selected mesh if sidecar is empty. The instance capacity is a hard
    /// bound. Submit uploads on the graphics queue before the first graph.
    [[nodiscard]] auto CreateMeshlet3D(Graphics::Device&, Graphics::CommandRecorder& uploads, Graphics::Format,
                                       const Assets::PackView&, Assets::AssetId mesh, UInt32 instanceCapacity,
                                       std::span<const Byte> sidecar = {})
        -> Graphics::Result<std::unique_ptr<MeshletPipeline>>;
}

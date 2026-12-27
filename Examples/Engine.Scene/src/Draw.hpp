#pragma once

#include <NGIN/Math/Geometry.hpp>
#include <NGIN/ShaderCompiler/Graphics.hpp>
#include <NGIN/World/World.hpp>
#if defined(SCENE_2D)
#include <NGIN/Renderer/TwoD.hpp>
#elif defined(SCENE_3D)
#include <NGIN/Renderer/ThreeD.hpp>
#else
#error Select a scene renderer
#endif

#include <algorithm>
#include <array>
#include <stdexcept>

namespace Player
{
    using namespace NGIN;
    namespace G = Graphics;
    namespace R = Renderer;
    namespace RG = RenderGraph;
    namespace SC = ShaderCompiler;

    template<class T>
    auto Require(G::Result<T> result) -> T
    {
        if (!result) throw std::runtime_error(result.error().message);
        return std::move(result).value();
    }

    struct Camera
    {
        Math::Vector3D origin;
        Math::Matrix4F projection;
    };

    auto View(float aspect) -> Camera
    {
        using namespace Math;
        constexpr auto right = Handedness::Right;
        constexpr auto reversed = ClipDepthRange::OneToZero;
#ifdef SCENE_2D
        const auto half = .85f / std::min(aspect, 1.f);
        return {Vector3D{0, .5, 2}, Orthographic(-half * aspect, half * aspect, -half, half, .1f, 20.f, right, reversed)};
#else
        const auto distance = 6.f / std::min(aspect, 1.f);
        const auto view = LookAt(Vector3F{0, 0, 0}, Vector3F{-1.5f, -1.25f, -6.f}, Vector3F{0, 1, 0}, right);
        return {Vector3D{.25 * distance, 1.5 + 1.25 * distance / 6, distance},
                Perspective(.79f, aspect, .1f, 1000.f, right, reversed) * view};
#endif
    }

    // Application-owned pass. It can be omitted without modifying the renderer.
    class Anchors
    {
    public:
        explicit Anchors(G::Device& device) : m_device(device) {}
        Anchors(const Anchors&) = delete;
        auto operator=(const Anchors&) -> Anchors& = delete;
        ~Anchors()
        {
            if (m_indices.device) (void)m_device.Destroy(m_indices);
            if (m_pipeline.device) (void)m_device.Destroy(m_pipeline);
        }

        void Load(G::CommandRecorder& cmd, G::Format format)
        {
            const auto code = SC::FormatFor(m_device.Info().api);
            const G::PipelineDesc desc{.vertex = SC::FindShader("Anchor.vs", code),
                                       .fragment = SC::FindShader("Anchor.ps", code),
                                       .colorFormat = format, .label = "Debug origins"};
            Require(SC::ValidatePipeline(desc, m_device.Info().api));
            m_pipeline = Require(m_device.CreatePipeline(desc));
            constexpr std::array<UInt32, 3> triangle{0, 1, 2};
            m_indices = Require(m_device.CreateBuffer({sizeof(triangle), G::Memory::Device, "Debug indices"}));
            const auto src = Require(m_device.CreateBuffer({sizeof(triangle), G::Memory::Upload, "Debug upload"}));
            Require(m_device.Write(src, 0, std::as_bytes(std::span(triangle))));
            Require(cmd.Barrier(m_indices, G::Access::Undefined, G::Access::CopyDest));
            Require(cmd.CopyBuffer(src, 0, m_indices, 0, sizeof(triangle)));
            Require(cmd.Barrier(m_indices, G::Access::CopyDest, G::Access::IndexRead));
            Require(m_device.Destroy(src)); // Recorder retains the upload until GPU completion.
        }

        void Add(RG::Graph& graph, R::Target target, const Math::Matrix4F& vp,
                 std::span<const R::Instance> items) const
        {
            Containers::Vector<G::Rect> bars;
            for (const auto& item : items)
            {
                const auto p = vp * Math::ToMatrix4(item.transform) * Math::Vector4F{0, 0, 0, 1};
                if (!(p.W() > 0 && p.Z() >= 0 && p.Z() <= p.W() &&
                      std::abs(p.X()) <= p.W() && std::abs(p.Y()) <= p.W())) continue;
                const auto x = UInt32((p.X() / p.W() + 1) * .5f * target.width);
                const auto y = UInt32((1 - p.Y() / p.W()) * .5f * target.height);
                if (x < 7 || y < 7 || x + 7 >= target.width || y + 7 >= target.height) continue;
                bars.PushBack(G::Rect{x - 7, y - 1, 15, 3});
                bars.PushBack(G::Rect{x - 1, y - 7, 3, 15});
            }
            if (!bars.Size()) return;
            Require(graph.Import(m_indices, G::Access::IndexRead));
            graph.Add({"Object origins", G::Queue::Graphics,
                       {{target.color, G::Access::ColorAttachment, true}, {m_indices, G::Access::IndexRead}},
                       [bars = std::move(bars), indices = m_indices, pipeline = m_pipeline, target]
                       (G::CommandRecorder& cmd, const RG::Resources& resources) -> G::Result<void> {
                           Require(cmd.BeginRendering(resources[target.color], {.preserve = true}));
                           Require(cmd.Bind(pipeline, {}));
                           Require(cmd.SetIndexBuffer(indices));
                           for (const auto bar : bars)
                           {
                               Require(cmd.Scissor(bar));
                               Require(cmd.DrawIndexed({3, 1, 0, 0, 0}));
                           }
                           return cmd.EndRendering();
                       }});
        }

    private:
        G::Device& m_device;
        G::Buffer m_indices{};
        G::Pipeline m_pipeline{};
    };

    class Drawing
    {
    public:
        Drawing(G::Device& device, G::Format format, const Assets::PackView& pack, const Scene::Document& scene)
            : m_device(device), m_anchors(device), m_format(format)
        {
            Containers::Vector<Assets::AssetId> meshes;
            for (const auto& object : scene.objects)
                if (object.mesh.value) meshes.PushBack(object.mesh);
            auto cmd = Require(device.Record());
            const std::span ids(meshes.data(), meshes.Size());
#ifdef SCENE_2D
            m_pipeline = Require(R::Create2D(device, cmd, format, pack, ids));
#else
            m_pipeline = Require(R::Create3D(device, cmd, format, pack, ids));
#endif
            m_anchors.Load(cmd, format);
            m_slots[0] = Require(device.Submit(Require(cmd.Close())));
        }

        void Drain()
        {
            for (auto& point : m_slots)
            {
                if (point.value) Require(m_device.Wait(point));
                point = {};
            }
        }

        void AddScene(RG::Graph& graph, R::Target target, const World::Snapshot& snapshot, bool debug)
        {
            const auto camera = View(float(target.width) / target.height);
            m_items.Clear();
            for (const auto& item : snapshot.objects)
            {
                const auto& t = item.tint.channels;
                m_items.PushBack(R::Instance{item.id, item.mesh, Math::RelativeToOrigin<float>(item.current, camera.origin),
                                            {t[0], t[1], t[2], t[3]}});
            }

            const std::span items(m_items.data(), m_items.Size());
            Require(m_pipeline->AddPasses(graph, target, camera.projection, items));
            if (debug) m_anchors.Add(graph, target, camera.projection, items);
        }

        void Render(const G::AcquiredImage& image, const World::Snapshot& snapshot, bool debug)
        {
            if (image.desc.format != m_format) throw std::runtime_error("Presentation format changed");
            auto& slot = m_slots[m_frame++ % m_slots.size()];
            if (slot.value) Require(m_device.Wait(slot));
            const R::Target target{image.texture, image.desc.width, image.desc.height};
            RG::Graph graph;
            Require(graph.Import(target.color, image.initial));
            AddScene(graph, target, snapshot, debug);
            graph.Add({"Present", G::Queue::Graphics, {{target.color, G::Access::Present}},
                       [](G::CommandRecorder&, const RG::Resources&) -> G::Result<void> { return {}; }, true});
            auto plan = Require(graph.Compile());
            slot = Require(plan.Execute(m_device)).back();
        }

    private:
        G::Device& m_device;
        Anchors m_anchors;
        G::Format m_format;
        std::unique_ptr<R::Pipeline> m_pipeline;
        Containers::Vector<R::Instance> m_items;
        std::array<G::QueuePoint, 3> m_slots{};
        UIntSize m_frame{};
    };
}

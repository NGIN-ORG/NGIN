#pragma once

#include <NGIN/Renderer/Providers.hpp>
#include "Geometry.hpp"

namespace NGIN::Renderer::Interior
{
    class StaticView final : public SceneView
    {
        static auto Convert(std::span<const Facet> facets) -> Geometry
        {
            if (facets.empty() || facets.size() > UINT32_MAX / 3)
                throw std::invalid_argument("Expected opaque facets");
            Geometry g;
            auto& material = g.materials.emplace_back();
            material.width = material.height = 1;
            material.maps[0] = {188, 188, 188, 255};
            material.maps[1] = {128, 128, 255, 255};
            material.maps[2] = {255, 180, 0, 255};
            for (const auto& face : facets)
            {
                const auto n = face.Normal();
                g.hits.push_back({{n[0], n[1], n[2], 0}, {.5f, .5f, .5f, 0}});
                for (auto point : face.points)
                {
                    g.indices.push_back(unsigned(g.vertices.size()));
                    g.vertices.push_back({point, n, 0, 0, {}});
                    g.triangles.push_back(point);
                }
            }
            g.casters = g.triangles;
            g.shutterStart = g.cartStart = unsigned(g.casters.size());
            g.opaque.push_back({0, unsigned(g.indices.size()), 0, {}});
            return g;
        }

    public:
        StaticView(const ViewSource& source, const ViewPipeline& pipeline)
            : m_pipeline(pipeline), m_renderer(source.device, source.format, source.displayDirectory,
                  {.compute = pipeline.traversal == Traversal::Compute, .indirect = pipeline.indirect,
                   .reflections = false}, Convert(source.facets))
        {
        }
        void Draw(const ViewFrame& f) override
        {
            Frame frame{.eye = f.eye, .forward = f.forward, .tanHalfFov = f.tanHalfFov,
                        .lights = m_pipeline.local == LocalMode::Off ? std::span<const Scene::Light>{} : f.lights,
                        .shadows = m_pipeline.ShadowSlots(), .aa = m_pipeline.aa,
                        .shadowResolution = m_pipeline.shadowResolution, .softShadows = m_pipeline.softShadows,
                        .shadowPolicy = m_pipeline.shadowPolicy,
                        .reflections = false, .fog = false, .glass = false};
            frame.surfaceBatches = m_pipeline.surface.batches;
            frame.surfaceSlices = m_pipeline.surface.slices;
            m_renderer.Draw(frame, f.target.texture, f.target.desc.width, f.target.desc.height, f.region, f.target.initial);
        }
        void Drain() override { m_renderer.Drain(); }

    private:
        ViewPipeline m_pipeline;
        Renderer m_renderer;
    };

    inline auto StaticProvider() -> Provider
    {
        return {"interior", Bit(IndirectMode::Off) | Providers.mask,
                Bit(LocalMode::Off) | Bit(LocalMode::Clustered), true, true, false,
                [](const ViewSource& s, const ViewPipeline& p) -> std::unique_ptr<SceneView> {
                    return std::make_unique<StaticView>(s, p);
                }, Providers.surface};
    }
}

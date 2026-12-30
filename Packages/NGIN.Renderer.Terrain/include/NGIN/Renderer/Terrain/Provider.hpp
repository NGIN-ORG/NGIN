#pragma once

#include <NGIN/Renderer/Providers.hpp>
#include "Geometry.hpp"
#include "Renderer.hpp"

namespace NGIN::Renderer::Terrain
{
    class StaticView final : public SceneView
    {
    public:
        StaticView(const ViewSource& source, const ViewPipeline& pipeline)
            : m_pipeline(pipeline), m_renderer(source.device)
        {
            if (source.facets.empty() || source.facets.size() > UINT32_MAX / 3)
                throw std::invalid_argument("Expected opaque facets");
            Geometry g;
            auto& model = g.models.emplace_back();
            model.worldSpace = true;
            model.id = 217;
            for (const auto& face : source.facets)
            {
                const auto n = face.Normal();
                for (auto point : face.points)
                {
                    model.indices.push_back(unsigned(model.vertices.size()));
                    model.vertices.push_back({point[0], point[1], point[2], n[0], n[1], n[2], 0, 0, .5f, .5f, .5f, 0});
                }
            }
            World::Instance instance;
            instance.id = 1;
            instance.mesh.value = model.id;
            instance.tint.channels = {1, 1, 1, 1};
            m_snapshot.objects.PushBack(instance);
            m_renderer.SetDisplayDirectory(source.displayDirectory);
            m_renderer.Load(g);
            m_renderer.SetAntialias(pipeline.aa);
            Lighting settings;
            settings.trace = pipeline.traversal;
            settings.view = pipeline.indirect == IndirectMode::Off ? LightingView::Ambient : LightingView::Surface;
            settings.indirect = pipeline.indirect;
            settings.SelectBudget({pipeline.surface.rays, pipeline.surface.history, pipeline.surface.settle});
            settings.tracedLocal = false;
            m_renderer.SetLighting(settings);
        }
        void Draw(const ViewFrame& f) override
        {
            Frame frame{f.eye, f.forward, f.tanHalfFov, 0, 0, m_snapshot};
            frame.weather.localMode = f.lights.empty() ? LocalMode::Off : m_pipeline.local;
            frame.weather.localLights = f.lights;
            frame.weather.localShadowSize = m_pipeline.shadowResolution;
            frame.weather.localShadowBudget = m_pipeline.ShadowSlots();
            frame.weather.softLocalShadows = m_pipeline.softShadows;
            frame.weather.shadowPolicy = m_pipeline.shadowPolicy;
            frame.weather.reflections = false;
            frame.weather.surfaceFilter = m_pipeline.surface.filter;
            m_renderer.Preview(frame, f.target, f.region);
        }
        void Drain() override { m_renderer.Drain(); }

    private:
        ViewPipeline m_pipeline;
        World::Snapshot m_snapshot;
        Renderer m_renderer;
    };

    inline auto StaticProvider() -> Provider
    {
        constexpr auto methods = Providers(true, false);
        return {"terrain", Bit(IndirectMode::Off) | methods.mask,
                Bit(LocalMode::Off) | Bit(LocalMode::Clustered), true, true, false,
                [](const ViewSource& s, const ViewPipeline& p) -> std::unique_ptr<SceneView> {
                    return std::make_unique<StaticView>(s, p);
                }, methods.surface};
    }
}

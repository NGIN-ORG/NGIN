#include "Controller.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <format>

namespace NGIN::Editor
{
    namespace WorldTools
    {
        auto Base(const Controller& app, const Scene::Landscape& land, float x, float z) -> float
        {
            const auto& w = land.world;
            if (w.id && w.base == Scene::BaseTerrain::Hills) return Scene::WorldElevation(w.seed, w.relief, x, z);
            if (w.id && w.base == Scene::BaseTerrain::Level) return 0;
            return app.groundHeight ? app.groundHeight(x, z, {}) : 0;
        }

        auto Sample(const Controller& app, const Scene::Landscape& land, float x, float z, float* elevation) -> Scene::Surface
        {
            return land.SampleWorld(x, z, [&](float u, float v) { return Base(app,land,u,v); }, elevation);
        }

        auto Cause(const Scene::Surface& s) -> std::string_view
        {
            if (s.road > 0) return "Road clearance";
            if (s.water > 0) return "Water and bank";
            if (s.exclude) return "Protection or exclusion";
            if (s.fernZone && s.fern > 0) return "Fern habitat";
            if (s.biome == Scene::Biome::Meadow) return "Clearing";
            if (s.forestZone || s.fernZone) return s.score > 0 ? "Habitat" : "Zero suitability";
            return "Base landscape";
        }

        auto Protect(const Session& doc, const Scene::Landscape& land, UInt64 id, bool fixed, float radius)
            -> std::optional<Scene::Protection>
        {
            if (fixed)
            {
                const auto transform = doc.WorldTransform(id);
                if (transform) return Scene::Protection{id, float((*transform)(0,3)), float((*transform)(2,3)), radius, true};
            }
            else
                for (const auto& t : land.trees)
                    if (t.id == id) return Scene::Protection{id, t.x, t.z, radius};
            return {};
        }

        auto Keep(Scene::Landscape& land, int x, int z, UInt64 id, float radius) -> std::string_view
        {
            const auto site = Scene::EvaluateSite(land, x, z);
            if (!site.accepted) return site.reason;
            if (!id || std::ranges::find(land.trees, id, &Scene::TreePlacement::id) != land.trees.end())
                return "Choose an unused tree ID";
            land.trees.PushBack({id, site.site.x, site.site.z, site.species, site.scale, site.site.appearance});
            land.world.suppressions.PushBack({x,z,0,id});
            land.world.protections.PushBack({id,site.site.x,site.site.z,radius});
            return {};
        }

        auto Issue(const Scene::Landscape& land) -> std::string
        {
            const auto& w = land.world;
            for (const auto& r : w.routes)
            {
                if (r.points.Size() < (r.kind == Scene::RouteKind::Lake ? 3 : 2))
                    return r.kind == Scene::RouteKind::Lake ? "Mark at least three lake corners" : "Place the next point";
                for (const auto& p : w.protections)
                    if (const auto d = w.Clearance(r, p); d < 0)
                        return std::format("Route {} overlaps {} {} by {:.2f} m", r.id, p.fixed ? "object" : "tree", p.id, -d);
            }
            if (const auto error = w.Diagnostic(); !error.empty()) return std::string(error);
            return land.Valid() ? "" : "Check placement and tree density";
        }

    }

    auto Controller::PlanPreview(bool validOnly) const -> const Scene::Landscape&
    {
        const auto& plan = land.plan;
        return plan.draft && !plan.before && plan.revision == Document().Revision() && (!validOnly || !plan.blocked)
            ? *plan.draft : Document().Document().landscape;
    }

    auto Controller::SurfacePreview() const -> const Scene::Landscape&
    {
        return m_drag.action == Action::Surface ? land.preview : PlanPreview();
    }

    auto Controller::PaintInScene() const -> bool
    {
        if (!landscapeTools || !landscapeSupported || !land.paintScene || Playing() || camera.orthographic || InspectMesh()) return false;
        return Showing(Panel::Landscape);
    }

    auto Controller::Ground(F32 x, F32 z) const -> F32
    {
        const auto& surface = SurfacePreview();
        if (groundHeight) return groundHeight(x, z, surface);
        float height{};
        WorldTools::Sample(*this,surface,x,z,&height);
        return height;
    }

    auto Controller::TerrainHit(Math::Vector2D pixel) const -> Utilities::Optional<Math::Vector2D>
    {
        if (!viewport.Contains(pixel) || camera.orthographic) return {};
        const auto eye = camera.Origin();
        const auto ray = camera.Direction(viewport, pixel);
        // Keep the ray on the original surface during a stroke. Repeating the
        // hit against the preview would move the next sample under a still pen.
        const auto& surface = PlanPreview(true);
        const auto above = [&](F64 t) {
            const auto p = eye + ray * t;
            const auto x = F32(p.X()), z = F32(p.Z());
            if (std::abs(x) > 1e6f || std::abs(z) > 1e6f) return 1.;
            if (groundHeight) return p.Y() - groundHeight(x,z,surface);
            float elevation{};
            WorldTools::Sample(*this,surface,x,z,&elevation);
            return p.Y() - elevation;
        };
        auto low = camera.distance * .0001;
        if (above(low) < 0) return {};
        for (auto high = low + .05; high <= 2048.; high += std::clamp(high * .05, .1, 4.))
        {
            if (above(high) <= 0)
            {
                for (int i = 0; i < 16; ++i)
                {
                    const auto mid = (low + high) * .5;
                    if (above(mid) > 0) low = mid;
                    else high = mid;
                }
                const auto p = eye + ray * high;
                return Math::Vector2D{p.X(), p.Z()};
            }
            low = high;
        }
        return {};
    }

    auto Controller::TrackLength() const -> F64
    {
        const auto& keys = Document().Document().landscape.camera;
        return keys.Size() ? std::max(600., std::min(5184000., keys[keys.Size() - 1].tick + 120.)) : 600.;
    }

    void Controller::Seek(F64 tick)
    {
        land.tick = std::clamp(tick, 0., TrackLength());
        const auto& landscape = Document().Document().landscape;
        if (!landscape.camera.Size()) return;
        const auto key = landscape.CameraAt(land.tick);
        camera.distance = 6;
        camera.yaw = -key.yaw;
        camera.pitch = -key.pitch;
        camera.fov = key.fov;
        camera.focus = {};
        camera.focus = Math::Vector3D{key.x, key.y, key.z} - camera.Origin();
    }

    void Controller::CameraCommand(Action action, UInt64 id)
    {
        if (camera.orthographic || Playing()) return;
        const bool running = land.running;
        land.running = false;
        if (action == Action::Angle)
        {
            constexpr auto step = 5 * std::numbers::pi / 180;
            camera.fov = std::clamp(camera.fov + (id ? step : -step), .1, 3.);
            return;
        }
        auto next = Document().Document().landscape;
        auto& keys = next.camera;
        if (action == Action::Route)
        {
            if (!running && keys.Size() >= 2)
            {
                if (land.tick >= keys[keys.Size() - 1].tick) Seek(keys[0].tick);
                land.running = true;
            }
            return;
        }
        {
            const auto tick = UInt64(std::round(land.tick));
            const auto at = std::ranges::lower_bound(keys, tick, {}, &Scene::CameraKey::tick);
            if (at != keys.end() && at->tick == tick) keys.Erase(UIntSize(at - keys.begin()));
            if (action == Action::AddKey)
            {
                const auto eye = camera.Origin();
                keys.PushBack({tick, F32(eye.X()), F32(eye.Y()), F32(eye.Z()), F32(-camera.yaw),
                               F32(std::clamp(-camera.pitch, -1.52, 1.52)), F32(camera.fov)});
                std::ranges::sort(keys, {}, &Scene::CameraKey::tick);
            }
        }
        if (Apply(m_scene->session.SetLandscape(std::move(next)))) land.tick = std::min(land.tick, TrackLength());
    }

}

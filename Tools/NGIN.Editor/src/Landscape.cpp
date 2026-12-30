#include "Controller.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace NGIN::Editor
{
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

    auto Controller::MapPoint(Viewport box, Math::Vector2D pixel) const -> Math::Vector2D
    {
        return land.center + Math::Vector2D{((pixel.X() - box.x) / box.width - .5) * land.extent,
                                           ((pixel.Y() - box.y) / box.height - .5) * land.extent};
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

    void Controller::LandscapeControls()
    {
        const auto p = Area(Panel::Landscape);
        if (!p.w || camera.orthographic || p.h < 360 || p.w < 216) return;
        if (land.plan.open) { PlanControls(p); return; }
        const auto x = p.x + 12, w = p.w - 24;
        const auto add = [&](Action a, float u, float v, float width, float height, UInt64 id = 0, bool enable = true) {
            const auto requiresTerrain = a == Action::Brush || a == Action::TerrainMode || a == Action::Surface ||
                                         a == Action::Strength || a == Action::Radius;
            controls.PushBack({a, id, {x + u, p.y + v, width, height},
                               !Playing() && enable && (landscapeSupported || !requiresTerrain)});
        };
        for (UInt64 i = 0; i < 8; ++i)
            add(Action::Brush, w * .25f * (i % 4), 11 + 30 * (i / 4), w * .25f, 27, i);
        add(Action::TerrainMode, 0, 73, w - 151, 26);
        add(Action::WorldTool, w - 148, 73, 44, 26, UInt64(WorldTools::Button::Open));
        add(Action::MapOrigin, w - 101, 73, 52, 26);
        add(Action::MapCamera, w - 48, 73, 48, 26);
        const auto size = std::min(w, p.h - 355);
        add(Action::Surface, (w - size) / 2, 108, size, size);
        const auto row = size + 134;
        for (int i = 0; i < 2; ++i)
        {
            add(Action::Radius, w - 61 + i * 31, row, 30, 25, i);
            add(Action::Strength, w - 61 + i * 31, row + 30, 30, 25, i,
                land.brush < 2 || land.brush == 4 || land.brush == 5);
            add(Action::Wind, w - 61 + i * 31, row + 60, 30, 25, i);
            add(Action::Angle, w - 61 + i * 31, row + 121, 30, 25, i);
        }
        add(Action::Timeline, 0, row + 152, w, 26);
        const auto& keys = Document().Document().landscape.camera;
        const auto exists = std::ranges::any_of(keys, [&](auto& key) { return key.tick == std::round(land.tick); });
        add(Action::AddKey, 0, row + 184, w * .36f, 28, exists);
        add(Action::RemoveKey, w * .36f, row + 184, w * .31f, 28, 0, exists);
        add(Action::Route, w * .67f, row + 184, w * .33f, 28, 0, keys.Size() >= 2);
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

    void Controller::LandscapeCommand(Action action, UInt64 id)
    {
        if (camera.orthographic || Playing()) return;
        if (!landscapeSupported && (action == Action::TerrainMode || action == Action::Brush ||
                                    action == Action::Radius || action == Action::Strength))
        {
            message = "Terrain painting is unavailable in this preview";
            return;
        }
        const bool running = land.running;
        land.running = false;
        if (action == Action::TerrainMode)
        {
            land.paintScene = !PaintInScene();
            if (land.paintScene)
            {
                overlay = {};
                desktop.Show(Panel::Landscape);
            }
            return;
        }
        if (action == Action::MapOrigin) { land.center = {}; land.extent = 64; return; }
        if (action == Action::MapCamera)
        {
            const auto eye = camera.Origin();
            land.center = Math::Vector2D{eye.X(), eye.Z()};
            return;
        }
        if (action == Action::Angle)
        {
            constexpr auto step = 5 * std::numbers::pi / 180;
            camera.fov = std::clamp(camera.fov + (id ? step : -step), .1, 3.);
            return;
        }
        if (action == Action::Strength)
        {
            if (land.brush == 4) land.biome = Scene::Biome(1 + (int(land.biome) + (id ? 0 : 2)) % 4);
            else if (land.brush == 5) land.species = Scene::Tree((int(land.species) + (id ? 1 : 2)) % 3);
            else land.strength = std::clamp(land.strength * (id ? 2 : .5f), .03125f, 2.f);
            return;
        }
        if (action == Action::Brush) { if (id < 8) land.brush = id; return; }
        if (action == Action::Radius)
        {
            if (land.brush == 5) land.treeScale = std::clamp(land.treeScale + (id ? .25f : -.25f), .25f, 2.5f);
            else land.radius = std::clamp(land.radius * (id ? 2 : .5f), .375f, 192.f);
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
        if (action == Action::Wind) next.wind = std::clamp(next.wind + (id ? .25f : -.25f), 0.f, 2.f);
        else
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

    void Controller::StampTree(Math::Vector2D point)
    {
        auto& trees = land.preview.trees;
        if (!land.grabbed)
        {
            if (land.brush == 5)
            {
                if (trees.Size() >= 4096) { message = "Tree placement limit reached"; return; }
                while (!land.nextTree || std::ranges::find(trees, land.nextTree, &Scene::TreePlacement::id) != trees.end())
                    ++land.nextTree;
                land.grabbed = land.nextTree++;
                land.grabOffset = {};
                trees.PushBack({land.grabbed, F32(point.X()), F32(point.Y()), land.species, land.treeScale});
            }
            else
            {
                UInt64 pick{};
                if (m_drag.id && previewLit)
                {
                    (void)Pick(mouse);
                    pick = previewHit.tree;
                }
                F64 best = land.radius;
                for (UIntSize i = 0; i < trees.Size(); ++i)
                {
                    const auto& tree = trees[i];
                    const auto offset = Math::Vector2D{tree.x, tree.z} - point;
                    const auto distance = Math::Length(offset);
                    if (pick ? tree.id != pick : distance > best) continue;
                    best = distance;
                    land.grabOffset = offset;
                    land.grabbed = tree.id;
                    if (pick) break;
                }
                if (!land.grabbed) { message = "No planted tree in range"; return; }
            }
        }
        const auto it = std::ranges::find(trees, land.grabbed, &Scene::TreePlacement::id);
        if (it == trees.end()) return;
        if (land.brush == 7) trees.Erase(UIntSize(it - trees.begin()));
        else
        {
            const auto p = point + land.grabOffset;
            it->x = F32(p.X());
            it->z = F32(p.Y());
            for (auto& pin : land.preview.world.protections)
                if (!pin.fixed && pin.id == it->id) { pin.x = it->x; pin.z = it->z; }
        }
        m_moved = true;
    }

    void Controller::Stamp(Math::Vector2D point)
    {
        if (land.plan.open) { PlanStamp(point); return; }
        if (!landscapeSupported) { message = "Terrain and tree editing unavailable in this preview"; return; }
        if (streamExtent[0] && (std::abs(point.X()) > streamExtent[0] || std::abs(point.Y()) > streamExtent[1]))
        {
            message = "Brush center outside the streamed landscape";
            return;
        }
        if (land.brush >= 5) { StampTree(point); return; }
        auto& disks = land.preview.strokes;
        const auto stamp = [&](Math::Vector2D at) {
            if (disks.Size() >= 4096) { message = "Landscape stroke limit reached"; return false; }
            const auto height = land.brush == 0 ? land.strength : land.brush == 1 ? -land.strength : 0.f;
            disks.PushBack({F32(at.X()), F32(at.Y()), land.radius, height, land.brush == 2 ? 2.f : 1.f,
                            land.brush == 3, land.brush == 4 ? land.biome : Scene::Biome::Natural});
            m_grab = at;
            m_moved = true;
            return true;
        };
        if (!m_continuousStroke) m_continuousStroke = stamp(point);
        // Keep disk spacing stable even when pointer events arrive in batches.
        while (m_continuousStroke)
        {
            const auto d = Math::Distance(point, m_grab);
            if (d < land.radius * .7 || !stamp(m_grab + (point - m_grab) * (.7 * land.radius / d))) break;
        }
    }

    void Controller::PaintLandscape(bool finish, bool cancel)
    {
        const auto& box = m_drag.box;
        if (!cancel && m_drag.action == Action::Timeline)
        {
            auto tick = std::round(std::clamp((mouse.X() - box.x) / box.width, 0., 1.) * TrackLength());
            // Snap the playhead to the nearest key within five screen pixels.
            auto best = 5 * TrackLength() / box.width;
            const auto raw = tick;
            for (const auto& k : Document().Document().landscape.camera)
                if (const auto d = std::abs(k.tick - raw); d < best) { best = d; tick = double(k.tick); }
            Seek(tick);
        }
        else if (!cancel && box.Contains(mouse))
        {
            if (!m_drag.id) Stamp(MapPoint(box, mouse));
            else if (const auto point = TerrainHit(mouse)) Stamp(*point);
            else m_continuousStroke = false;
        }
        else m_continuousStroke = false;
        if (finish || cancel)
        {
            if (!cancel && m_drag.action == Action::Surface && m_moved)
            {
                if (land.plan.open) Propose(std::move(land.preview));
                else if (land.brush >= 5 && !land.preview.world.id && !land.preview.Valid())
                    message = "Plant within ±512 m, up to 8 trees per 16 m cell";
                else Apply(m_scene->session.SetLandscape(std::move(land.preview)));
            }
            land.grabbed = 0;
            land.preview = {};
            m_drag = {};
            m_moved = m_continuousStroke = false;
        }
        Reflow();
    }
}

#include "Controller.hpp"

#include <algorithm>
#include <cmath>

namespace NGIN::Editor
{
    auto Controller::SurfacePreview() const -> const Scene::Landscape&
    {
        return m_drag.action == Action::Surface ? land.preview : Document().Document().landscape;
    }

    auto Controller::TrackLength() const -> F64
    {
        const auto& keys = Document().Document().landscape.camera;
        return keys.Size() ? std::max(600., std::min(5184000., keys[keys.Size() - 1].tick + 120.)) : 600.;
    }

    void Controller::LandscapeControls()
    {
        const auto p = Area(Panel::Landscape);
        if (!p.w || camera.orthographic || p.h < 330 || p.w < 216) return;
        const auto x = p.x + 12, w = p.w - 24;
        const auto add = [&](Action a, float u, float v, float width, float height, UInt64 id = 0, bool enable = true) {
            controls.PushBack({a, id, {x + u, p.y + v, width, height}, !Playing() && enable});
        };
        for (UInt64 i = 0; i < 4; ++i) add(Action::Brush, w * .25f * i, 11, w * .25f, 27, i);
        const auto size = std::min(w, p.h - 231);
        add(Action::Surface, (w - size) / 2, 48, size, size);
        const auto row = size + 72;
        for (int i = 0; i < 2; ++i)
        {
            add(Action::Radius, w - 61 + i * 31, row, 30, 25, i);
            add(Action::Wind, w - 61 + i * 31, row + 30, 30, 25, i);
        }
        add(Action::Timeline, 0, row + 91, w, 26);
        const auto& keys = Document().Document().landscape.camera;
        const auto exists = std::ranges::any_of(keys, [&](auto& key) { return key.tick == std::round(land.tick); });
        add(Action::AddKey, 0, row + 123, w * .36f, 28, exists);
        add(Action::RemoveKey, w * .36f, row + 123, w * .31f, 28, 0, exists);
        add(Action::Route, w * .67f, row + 123, w * .33f, 28, 0, keys.Size() >= 2);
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
        const bool running = land.running;
        land.running = false;
        if (action == Action::Brush) { land.brush = id; return; }
        if (action == Action::Radius)
        {
            land.radius = std::clamp(land.radius * (id ? 2 : .5f), .375f, 192.f);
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
            const Math::Vector2D point{((mouse.X() - box.x) / box.width - .5) * land.extent,
                                       ((mouse.Y() - box.y) / box.height - .5) * land.extent};
            auto& disks = land.preview.strokes;
            const auto stamp = [&](Math::Vector2D at) {
                if (disks.Size() >= 4096) { message = "Landscape stroke limit reached"; return false; }
                disks.PushBack({F32(at.X()), F32(at.Y()), land.radius, land.brush == 0 ? .25f : land.brush == 1 ? -.25f : 0.f,
                                land.brush == 2 ? 2.f : 1.f, land.brush == 3});
                m_grab = at;
                return true;
            };
            if (!m_moved) m_moved = stamp(point);
            // Use world-space spacing, independent of OS pointer sampling.
            while (m_moved)
            {
                const auto d = Math::Distance(point, m_grab);
                if (d < land.radius * .7 || !stamp(m_grab + (point - m_grab) * (.7 * land.radius / d))) break;
            }
        }
        if (finish || cancel)
        {
            if (!cancel && m_drag.action == Action::Surface && m_moved)
                Apply(m_scene->session.SetLandscape(std::move(land.preview)));
            land.preview = {};
            m_drag = {};
            m_moved = false;
        }
        Reflow();
    }
}

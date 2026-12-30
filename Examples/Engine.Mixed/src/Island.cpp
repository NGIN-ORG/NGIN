#include "Island.hpp"
#include <NGIN/Math/Geometry.hpp>
#include <algorithm>
#include <cmath>

namespace Island
{
    void Control(Settings& settings, bool& paused, const Platform::InputFrame& input)
    {
        using K = Platform::Key;
        if (input.Pressed(K::Space)) paused = !paused;
        if (input.Pressed(K::N))
        {
            settings.normals = settings.meshlets || !settings.normals;
            settings.meshlets = settings.overdraw = false;
        }
        if (input.Pressed(K::M))
        {
            settings.meshlets = settings.overdraw || !settings.meshlets;
            settings.overdraw = false;
        }
        if (input.Pressed(K::D))
        {
            settings.meshlets = true;
            settings.overdraw = !settings.overdraw;
        }
        if (input.Pressed(K::L)) settings.showLevels = !settings.showLevels;
        if (input.Pressed(K::Up)) settings.errorPixels = std::min(settings.errorPixels * 2, 256.f);
        if (input.Pressed(K::Down)) settings.errorPixels = std::max(settings.errorPixels * .5f, .125f);
        if (input.Pressed(K::O)) settings.outline = !settings.outline;
        if (input.Pressed(K::S)) settings.sprites = !settings.sprites;
        if (input.Pressed(K::I)) settings.inspect = true;
    }

    auto Compose(const World::Snapshot& snapshot, float time, const Math::Matrix4F* editor, float pixelAspect) -> C::Scene
    {
        using namespace Math;
        C::Scene result;
        Vector3F fox{};
        bool showFox{};
        for (const auto& item : snapshot.objects)
        {
            AffineMatrix3F m;
            for (unsigned r = 0; r < 3; ++r)
                for (unsigned c = 0; c < 4; ++c)
                    m(r, c) = float(item.current(r, c));
            // The authored rest pose is the origin of each water animation.
            if (item.id >= 100 && item.id <= 106)
                m(2, 3) += .08f * std::sin(time * 2 + (int(item.id) - 103));
            if (item.id >= 200 && item.id <= 205)
                m(1, 3) -= std::fmod(time * 1.8f + float(item.id - 200) * .4f, 1.7f);
            if (item.id >= 210 && item.id <= 215)
                m(1, 3) += .024f * std::sin(float(item.id - 210) * 5 + time * 4);
            if (item.id >= 220 && item.id <= 225)
            {
                const float drift = std::fmod(time + float(item.id - 220) * .713f, 1.f);
                m(1, 3) -= drift * .55f;
                m(2, 3) += drift * .13f;
            }
            if (item.id == 10)
            {
                showFox = true;
                fox = Vector3F{m(0, 3) + .07f, m(1, 3) + .03f, m(2, 3)};
            }
            const auto& t = item.tint.channels;
            result.terrain.PushBack({item.id, item.mesh, m, {t[0], t[1], t[2], t[3]}});
        }
        constexpr auto right = Handedness::Right;
        constexpr auto reversed = ClipDepthRange::OneToZero;
        const auto swing = .14f * std::sin(.63f * time);
        for (unsigned index = 0; index < (editor ? 1u : 2u); ++index)
        {
            auto& view = result.views[index];
            const float angle = (index ? -.53f : .46f) + swing;
            const auto eye = Vector3F{8 * std::sin(angle), 5, 8 * std::cos(angle)};
            view.camera = editor ? *editor :
                Orthographic(-3.55f, 3.55f, -3.994f, 3.994f, .1f, 30.f, right, reversed) *
                LookAt(eye, Vector3F{0,.55f,0}, Vector3F{0,1,0}, right);
            view.pixels = Orthographic(0.f, float(Width), -float(Height), 0.f, .1f, 10.f, right, reversed);
            const auto overlay = [&](UInt64 mesh, float x, float y, float z, float scale, Renderer::Material tint) {
                const auto v = view.camera * Vector4F{x,y,z,1};
                if (v[3] < .01f) return;
                const auto u = std::round((v[0] / v[3] + 1) * (.5f * Width));
                const auto h = std::round((v[1] / v[3] - 1) * (.5f * Height));
                view.sprites.PushBack({view.sprites.Size() + 1, {mesh},
                    AffineMatrix3F{scale * pixelAspect,0,0,u, 0,scale,0,h, 0,0,1,-1}, tint});
            };
            if (showFox)
                overlay(7401 + UInt64(time * 2) % 2, fox.X(), fox.Y(), fox.Z(), 44.f, {});
            for (unsigned i = 0; i < 9; ++i)
            {
                const float phase = time + i * 19.55f;
                overlay(7409 + (UInt64(time * 6) + i) % 2, std::cos(phase) * 1.91f,
                        1.17f + .66f * std::sin(phase * 2.21f), std::sin(phase) * 1.69f,
                        i % 3 ? 16.f : 26.f, {1, .98f, .88f, .72f + i * .03f});
            }
        }
        return result;
    }
}

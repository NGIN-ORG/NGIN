#include "Game.hpp"
#include "Route.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace Forest
{
    namespace
    {
        constexpr float Markers[] = {6, 1, -5, -11, -18};

        auto IsCut(const NGIN::Scene::CameraKey& a, const NGIN::Scene::CameraKey& b) -> bool
        {
            return b.tick == a.tick + 1 &&
                   std::max(std::abs(a.x - b.x), std::abs(a.z - b.z)) >= 2 * Cell::Side;
        }
        struct Lookout
        {
            std::string_view name;
            float x, z, yaw, pitch, lift;
        };
        constexpr Lookout Lookouts[]{
            {"KINGFISHER BEND", 202, -120.9f, -1.02f, -.12f, .29f},
            {"COPPER HOLLOW", 142, -255, -.35f, -.075f, 0},
            {"FERN RIDGE", -140, 249, -.89f, -.11f, .32f},
            {"BIRCHWOOD", 144, -109, 1.57f, -.07f, 0},
            {"CROW FLIGHT", -291, 74, 1.31f, -.204f, 14.15f}
        };
        auto ToEngine(Vec3 v) -> E::Vec3
        {
            return E::Vec3{v.x, v.y, v.z};
        }
        auto FromEngine(E::Vec3 v) -> Vec3
        {
            return {v[0], v[1], v[2]};
        }

        // Five seven-bit columns per glyph, drawn in one instanced screen-space batch.
        constexpr unsigned char Alphabet[][5] = {
            {126, 9, 9, 9, 126},   {127, 73, 73, 73, 54}, {62, 65, 65, 65, 34},   {127, 65, 65, 34, 28},
            {127, 73, 73, 73, 65}, {127, 9, 9, 9, 1},     {62, 65, 73, 73, 122},  {127, 8, 8, 8, 127},
            {65, 65, 127, 65, 65}, {32, 64, 65, 63, 1},   {127, 8, 20, 34, 65},   {127, 64, 64, 64, 64},
            {127, 2, 12, 2, 127},  {127, 4, 8, 16, 127},  {62, 65, 65, 65, 62},   {127, 9, 9, 9, 6},
            {62, 65, 81, 33, 94},  {127, 9, 25, 41, 70},  {38, 73, 73, 73, 50},   {1, 1, 127, 1, 1},
            {63, 64, 64, 64, 63},  {31, 32, 64, 32, 31},  {127, 32, 24, 32, 127}, {99, 20, 8, 20, 99},
            {3, 4, 120, 4, 3},     {97, 81, 73, 69, 67},  {62, 81, 73, 69, 62},   {0, 66, 127, 64, 0},
            {98, 81, 73, 73, 70},  {34, 65, 73, 73, 54},  {24, 20, 18, 127, 16},  {39, 69, 69, 69, 57},
            {62, 73, 73, 73, 50},  {1, 113, 9, 5, 3},     {54, 73, 73, 73, 54},   {38, 73, 73, 73, 62},
            {32, 16, 8, 4, 2}};
    }

    auto Game::Floor(float x, float z) const -> float
    {
        const auto ground = m_world.Ground(x, z, m_voxel);
        return m_route && !m_voxel ? m_route->Floor(x, z, ground) : ground;
    }

    Game::Game(bool voxel, const Route* route)
        : m_world(route ? route->Landscape() : NGIN::Scene::Landscape{}), m_route(route), m_voxel(voxel)
    {
        const auto terrain = [](float x, float z, void *context) {
            const auto &game = *static_cast<Game *>(context);
            return game.Floor(x, z);
        };
        m_physics.SetTerrain(terrain, this);
        m_particles.SetTerrain(terrain, this);
        m_particles.SetSource(&m_physics);
        Restart();
        if (!m_runtime.Register(m_physics) || !m_runtime.Register(m_particles) ||
            !m_runtime.SetEnabled("Physics", true) || !m_runtime.SetEnabled("Particles", true))
            throw std::runtime_error("Cannot activate simulation plugins");
        m_sprites.Reserve(320);
        m_glyphs.Reserve(1024);
    }

    void Game::Restart()
    {
        m_eye = {Trail(10), Floor(Trail(10), 10) + 1.65f, 10};
        m_yaw = std::atan2(Trail(2) - m_eye.x, 8.f);
        m_pitch = m_voxel ? -.24f : -.035f;
        m_zoom = .59f;
        m_time = m_vertical = m_flash = 0;
        m_paused = m_fly = false;
        m_collected = m_lookout = 0;
        m_particles.SetOrigin(ToEngine(m_eye));
        m_runtime.Reset();
    }

    auto Game::Forward() const -> Vec3
    {
        return {std::sin(m_yaw) * std::cos(m_pitch), std::sin(m_pitch), -std::cos(m_yaw) * std::cos(m_pitch)};
    }

    auto Game::TrailInput() const -> P::InputFrame
    {
        P::InputFrame input;
        if (m_collected == std::size(Markers))
            input.Set(P::Key::R, true);
        else
        {
            const float z = Markers[m_collected];
            const float bearing = std::atan2(Trail(z) - m_eye.x, m_eye.z - z);
            input.Set(P::Key::W, true);
            input.dragX = (bearing - m_yaw) / .005f;
        }
        return input;
    }

    auto Game::Update(const P::InputFrame &input, float dt) -> bool
    {
        using K = P::Key;
        const auto pressed = [&](K key) { return input.Pressed(key); };
        const auto axis = [&](K plus, K minus) { return float(input.Down(plus)) - float(input.Down(minus)); };
        bool reload = false;
        if (pressed(K::V))
        {
            m_voxel = !m_voxel;
            reload = true;
        }
        if (reload || pressed(K::R)) Restart();
        if (pressed(K::Tab)) m_help = !m_help;
        if (pressed(K::H)) m_hud = !m_hud;
        if (pressed(K::F))
        {
            m_fly = !m_fly;
            m_vertical = 0;
        }
        if (pressed(K::G)) m_wind = !m_wind;
        if (pressed(K::N)) m_day = !m_day;
        if (pressed(K::C)) m_shadows = !m_shadows;
        if (pressed(K::P)) m_paused = !m_paused;
        const auto toggle = [&](std::string_view name) {
            if (!m_runtime.SetEnabled(name, !m_runtime.Enabled(name)))
                throw std::runtime_error("Plugin rejected the state change");
        };
        if (pressed(K::Digit1)) toggle("Physics");
        if (pressed(K::Digit2)) toggle("Particles");
        for (unsigned i = 0; !m_voxel && i < std::size(Lookouts); ++i)
        {
            if (!pressed(K(int(K::Digit3) + i))) continue;
            const auto& spot = Lookouts[i];
            m_eye = {spot.x, Floor(spot.x,spot.z) + 1.65f + spot.lift, spot.z};
            m_yaw = spot.yaw;
            m_pitch = spot.pitch;
            m_fly = spot.lift > 0;
            m_vertical = 0;
            m_lookout = i + 1;
            m_particles.SetOrigin(ToEngine(m_eye));
        }

        dt = std::clamp(dt, 0.f, .125f);
        m_yaw += input.dragX * .005f;
        m_pitch -= input.dragY * .005f;
        m_yaw += axis(K::Right, K::Left) * dt * 1.65f;
        m_pitch = std::clamp(m_pitch + axis(K::Up, K::Down) * dt * 1.3f, -1.52f, 1.52f);
        m_zoom = std::clamp(m_zoom - input.wheel * .035f, .25f, .92f);
        const auto forward = Forward();
        if (m_voxel)
        {
            if (pressed(K::Z)) reload |= m_world.Undo();
            if (pressed(K::Y)) reload |= m_world.Redo();
            if (pressed(K::B)) reload |= m_world.EditVoxel(m_eye, forward, true);
            if (pressed(K::Delete) || pressed(K::X)) reload |= m_world.EditVoxel(m_eye, forward, false);
        }
        if (m_paused) return reload;
        const Vec3 right{std::cos(m_yaw), 0, std::sin(m_yaw)};
        const auto direction = right * axis(K::D, K::A) +
                               (m_fly ? forward : Vec3{right.z, 0, -right.x}) * axis(K::W, K::S) +
                               Vec3{0, m_fly ? axis(K::E, K::Q) : 0, 0};
        const auto speed = input.Down(K::Shift) ? 7.f : 3.2f;
        m_eye = m_eye + Unit(direction) * (speed * dt);
        const float reach = m_voxel ? 28.f : float(Cell::Side * Cell::Radius) - 12.f;
        m_eye.x = std::clamp(m_eye.x, -reach, reach);
        m_eye.z = std::clamp(m_eye.z, -reach, reach);
        const auto floor = Floor(m_eye.x, m_eye.z) + 1.65f;
        if (!m_fly)
        {
            if (pressed(K::Space) && m_eye.y <= floor + .04f) m_vertical = 5.3f;
            m_vertical -= 13.f * dt;
            m_eye.y += m_vertical * dt;
            if (m_eye.y <= floor) m_vertical = 0;
        }
        m_eye.y = std::clamp(m_eye.y, floor, 38.f);
        if (P::Binding{K::MouseRight, K::Enter}.Pressed(input) && m_runtime.Enabled("Physics"))
            m_physics.Throw(ToEngine(m_eye + forward * .45f), ToEngine(forward * 12.f + Vec3{0, 2, 0}));
        m_particles.SetOrigin(ToEngine(m_eye));
        m_runtime.Advance(dt);
        m_time = float(m_runtime.TickCount() * E::Runtime::FixedSeconds);
        m_flash = std::max(0.f, m_flash - dt);
        if (m_collected < std::size(Markers))
        {
            const float z = Markers[m_collected], dx = m_eye.x - Trail(z), dz = m_eye.z - z;
            if (dx * dx + dz * dz < 1.6f && m_eye.y < Floor(Trail(z), z) + 3.f)
            {
                ++m_collected;
                m_flash = 1.4f;
            }
        }
        return reload;
    }

    void Game::Overlay(unsigned width, unsigned height)
    {
        constexpr unsigned gold = 0xffd485, white = 0xf3f6e8, mint = 0x9fe5c7, ink = 0x0b201f;
        const float s = width >= 930 && height >= 520 ? 2.f : 1.f;
        const float w = width / s, h = height / s;
        auto rect = [&](float x, float y, float a, float b, unsigned rgb, float opacity) {
            m_glyphs.PushBack({x * s, y * s, a * s, b * s, ~0u, ~0u, rgb, opacity});
        };
        auto text = [&](float x, float y, std::string_view word, unsigned rgb) {
            for (char c : word)
            {
                if (c != ' ')
                {
                    const auto *g = Alphabet[c == '/' ? 36 : c >= 'A' ? c - 'A' : c - '0' + 26];
                    m_glyphs.PushBack({x * s, y * s, 5 * s, 7 * s,
                                       unsigned(g[0] | (g[1] << 7) | (g[2] << 14) | (g[3] << 21)), g[4], rgb, 1});
                }
                x += 6;
            }
        };
        const float cx = std::floor(w / 2), cy = std::floor(h / 2);
        rect(cx - 3, cy, 7, 1, white, .8f);
        rect(cx, cy - 3, 1, 7, white, .8f);
        rect(10, 10, 148, 34, ink, .8f);
        rect(10, 10, 2, 34, gold, 1);
        text(19, 17, m_voxel ? "BRIAR / VOXEL" : "BRIAR / FOREST", white);
        text(19, 30, "AMBER", gold);
        for (unsigned i = 0; i < 5; ++i)
            rect(56 + i * 18, 31, 15, 4, i < m_collected ? gold : white, i < m_collected ? 1.f : .25f);
        if (w >= 315)
        {
            rect(w - 127, 10, 117, 20, ink, .78f);
            text(w - 120, 17, m_paused ? "PAUSED" : m_fly ? "FLIGHT" : "ON FOOT", mint);
            text(w - 68, 17, "TAB GUIDE", white);
        }
        if (m_help)
        {
            rect(10, 50, 201, 156, ink, .94f);
            text(19, 59, "FIELD GUIDE", mint);
            text(19, 74, "WASD MOVE   SHIFT RUN", white);
            text(19, 85, "DRAG LOOK   WHEEL ZOOM", white);
            text(19, 96, "SPACE JUMP  F FLY  Q/E HEIGHT", white);
            text(19, 107, "ENTER THROW   V CHANGE WORLD", white);
            text(19, 118, "P PAUSE  R RESET  H HIDE HUD", white);
            text(19, 129, "N LIGHT  C SHADOWS  G WIND", white);
            text(19, 144, m_runtime.Enabled("Physics") ? "1 PHYSICS ON" : "1 PHYSICS OFF", gold);
            text(19, 155, m_runtime.Enabled("Particles") ? "2 PARTICLES ON" : "2 PARTICLES OFF", gold);
            text(19, 170, m_voxel ? "VOXELS   B BUILD   X REMOVE" : "3 4 5 6 7   FOREST LOOKOUTS", white);
            text(19, 181, m_voxel ? "Z UNDO   Y REDO" : "R RETURN TO TRAIL", white);
            text(19, 193, "ESC EXIT    M SOUND", mint);
        }
        if (!m_lookout && m_collected < std::size(Markers))
        {
            // Keep the objective discoverable when the player leaves the path.
            const float z = Markers[m_collected];
            const float bearing = std::atan2(Trail(z) - m_eye.x, m_eye.z - z) - m_yaw;
            const auto offset = std::atan2(std::sin(bearing), std::cos(bearing));
            if (std::abs(offset) > std::atan(m_zoom * w / h) * .88f)
            {
                const float side = offset < 0 ? -1.f : 1.f;
                const float x = side < 0 ? 9 : w - 11;
                for (int j = -5; j <= 5; ++j)
                    rect(x - side * std::abs(j), cy + j, 3, 1, gold, 1);
            }
        }
        const std::string_view hint = m_lookout          ? Lookouts[m_lookout-1].name
                                      : m_collected == 5   ? "TRAIL COMPLETE    R PLAY AGAIN"
                                      : m_flash > 0      ? "AMBER FOUND"
                                      : m_voxel          ? "B BUILD    X REMOVE    Z UNDO    Y REDO"
                                      : m_collected == 0 ? "FOLLOW THE AMBER    WASD MOVE    DRAG LOOK"
                                                         : "FOLLOW THE AMBER";
        const float half = float(hint.size()) * 3;
        rect(cx - half - 8, h - 31, 2 * half + 16, 20, ink, .78f);
        text(cx - half, h - 24, hint, gold);
    }

    auto Game::Extract(unsigned width, unsigned height) -> Frame
    {
        m_sprites.Clear();
        for (const auto &body : m_physics.Bodies())
            m_sprites.PushBack({FromEngine(body.position), body.radius, {1.5f, .28f, .042f}, 1});
        AmberLight amber;
        if (m_collected < std::size(Markers))
        {
            const float z = Markers[m_collected], x = Trail(z);
            const auto y = Floor(x, z) + 1.1f + .12f * std::sin(m_time * 2);
            amber = {{x, y, z}, 2.f + .18f * std::sin(m_time * 3)};
            m_sprites.PushBack({amber.position, .48f, {2.8f, 1.08f, .1f}, 2});
        }
        for (const auto &item : m_particles.Items())
            m_sprites.PushBack({FromEngine(item.position), item.radius * 3.4f,
                                (item.spark ? Vec3{4, 1, .1f} : Vec3{1.35f, 1.2f, .26f}) * item.brightness, 0});
        m_glyphs.Clear();
        if (m_hud) Overlay(width, height);
        return {m_eye,
                Forward(),
                m_time,
                m_day ? 1.f : 0.f,
                m_wind && !m_voxel ? m_world.Landscape().wind : 0.f,
                m_zoom,
                m_shadows,
                amber,
                {m_sprites.begin(), m_sprites.Size()},
                {m_glyphs.begin(), m_glyphs.Size()},
                true,
                m_route && !m_voxel ? m_route->Lights() : Lanterns{}};
    }

    auto Game::FirstCameraCut() const -> std::optional<Vec3>
    {
        const auto& keys = m_world.Landscape().camera;
        for (std::size_t i = 1; i < keys.Size(); ++i)
            if (IsCut(keys[i-1], keys[i])) return Vec3{keys[i].x, keys[i].y, keys[i].z};
        return {};
    }

    auto Game::Camera(unsigned width, unsigned height, double tick) -> Frame
    {
        const auto& landscape = m_world.Landscape();
        if (m_voxel || !landscape.camera.Size()) throw std::runtime_error("No forest camera route");
        // A display refreshing between two adjacent cut keys must never
        // fly through the intervening terrain for one frame.
        const auto& keys = landscape.camera;
        const auto next = std::ranges::lower_bound(keys, tick, {}, &NGIN::Scene::CameraKey::tick);
        const bool hold = next != keys.begin() && next != keys.end() && tick < next->tick && IsCut(*(next - 1), *next);
        const auto key = hold ? *(next - 1) : landscape.CameraAt(tick);
        auto frame = Extract(width, height);
        frame.eye = {key.x, key.y, key.z};
        frame.forward = {std::sin(key.yaw) * std::cos(key.pitch), std::sin(key.pitch),
                         -std::cos(key.yaw) * std::cos(key.pitch)};
        frame.fov = std::tan(key.fov * .5f);
        frame.seconds = float(tick / 60);
        frame.amber = {};
        frame.sprites = {};
        frame.hud = {};
        return frame;
    }
}

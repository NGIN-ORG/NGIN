#include "Drawing.hpp"

#include <cmath>

namespace Moss
{
    namespace
    {
        constexpr auto Sprites = [] {
            std::array<Assets::AssetId, 10> ids{};
            for (unsigned i = 0; i < ids.size(); ++i) ids[i].value = 7401 + i;
            return ids;
        }();

        auto Pose(const Runner& h, unsigned tick) -> int
        {
            if (!h.grounded && tick) return h.vy < 0 ? 6 : 7;
            if (h.vx) return 2 + h.stride / 9 % 4;
            return (tick / 60) % 2;
        }
    }

    Drawing::Drawing(G::Device& device, G::Format format, const Assets::PackView& pack, const Level& level)
        : m_level(level), m_scenery(level),
          m_canvas(device, format, pack, Sprites, Width, Height, {m_scenery.Pixels().data(), m_scenery.Pixels().Size()})
    {
        static_assert(Scenery::Planes == Canvas::Layers::Planes);
    }

    Drawing::~Drawing() = default;
    void Drawing::Drain() { m_canvas.Drain(); }
    void Drawing::Load(const Assets::PackView& pack) { m_canvas.Load(pack, Sprites); }

    void Drawing::Paint(const Level& level)
    {
        if (m_level == level) return;
        m_scenery.Repaint(level, m_level);
        m_canvas.Paint({m_scenery.Pixels().data(), m_scenery.Pixels().Size()});
        m_level = level;
    }

    auto Drawing::Scene(const Game& game, const Screen& screen) -> Canvas::Scene
    {
        const auto& camera = screen.camera;
        const auto& h = game.Hero();
        const auto tick = game.Time();
        Canvas::Scene view{camera.x, camera.y, camera.width, camera.height, float(tick) / Ticks,
                           screen.editing && screen.grid, screen.unshadowed, screen.flatNormals};
        m_items.Clear();
        const auto add = [&](Point p, int pose, int direction, UInt64 id) {
            if (p.x < camera.x - 32 || p.x > camera.x + camera.width + 32) return;
            m_items.PushBack({id, {7401 + UInt64(pose)}, Math::AffineMatrix3F{
                16.f * direction, 0, 0, float(p.x - camera.x), 0, 16, 0, float(camera.y - p.y), 0, 0, 1, -2}});
        };
        int next = 1;
        const auto ember = [&](Point p, unsigned index) {
            p.y += int(2 * std::sin((tick + index * 51) * .043));
            add(p, 8 + int((tick / 16 + index) % 2), 1, index + 2);
            if (p.x >= camera.x - 30 && p.x < camera.x + camera.width + 30 && next < 4)
                view.lights[next++] = {float(p.x), float(p.y), 1.f / 44, 1.24f};
        };
        if (screen.editing)
        {
            for (int j = 0; j < Rows; ++j)
                for (int i = 0; i < Columns; ++i)
                    if (m_level.Get(i,j) == '*') ember({i * Tile + 8, j * Tile + 7}, j * Columns + i);
            if (const auto start = m_level.Find('P'); start.x >= 0) add(start, 0, 1, 1);
        }
        else
        {
            for (auto id : game.Embers())
            {
                const auto& item = game.Ember(id);
                if (item.lit) ember(item.position, item.index);
            }
            add(h.foot, Pose(h, tick), h.direction, 1);
            view.lights[0] = {float(h.foot.x), float(h.foot.y - 13), 1.f / 54, .69f};
        }

        if (screen.unlit)
            for (auto& light : view.lights) light = {};
        m_hud.Draw(game, m_level, screen);
        const auto& marks = m_hud.Marks();
        view.marks = {marks.data(), marks.Size()};
        view.sprites = {m_items.data(), m_items.Size()};
        return view;
    }

    void Drawing::Present(const G::AcquiredImage& image, const Game& game, const Screen& screen)
    {
        m_canvas.Present(image, Scene(game, screen));
    }

    void Drawing::Preview(R::Target target, G::Rect viewport, const Game& game, const Screen& screen,
                          float centerX, float centerY, float scale)
    {
        auto scene = Scene(game, screen);
        scene.centerX = centerX;
        scene.centerY = centerY;
        scene.scale = scale;
        m_canvas.Draw(target, viewport, scene);
    }

    auto Drawing::Capture(const Game& game, const Screen& screen, unsigned width, unsigned height) -> Image
    {
        return m_canvas.Capture(Scene(game, screen), width, height);
    }
}

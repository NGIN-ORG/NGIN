#include "Game.hpp"

#include <NGIN/IO/FileSystemUtilities.hpp>
#include <NGIN/IO/LocalFileSystem.hpp>
#include <algorithm>
#include <bit>
#include <charconv>
#include <cmath>
#include <format>
#include <stdexcept>

namespace Moss
{
    namespace
    {
        auto Read(const IO::Path& path) -> Text::String
        {
            IO::LocalFileSystem fs;
            auto file = IO::ReadAllText(fs, path);
            if (!file) throw std::runtime_error(file.error().message.CStr());
            return std::move(*file);
        }

        auto Line(std::string_view& text) -> std::string_view
        {
            auto line = text.substr(0, text.find('\n'));
            text.remove_prefix(std::min(line.size() + 1, text.size()));
            if (line.ends_with('\r')) line.remove_suffix(1);
            return line;
        }

        constexpr int Half = 6, Body = 19;
        auto Cell(int v) -> int { return v < 0 ? -1 : v / Tile; }
        auto Foot(int x, int y) -> Point { return {x * Tile + Tile / 2, (y + 1) * Tile}; }
        auto Near(Point a, Point b, int x, int y) -> bool
        {
            return std::abs(a.x - b.x) <= x && std::abs(a.y - b.y) <= y;
        }
    }

    Level::Level()
    {
        for (auto& strip : strips) strip.fill('.');
    }

    auto Level::Get(int x, int y) const -> char
    {
        if (x < 0 || y < 0 || x >= Columns || y >= Rows) return '.';
        return strips[x / Chunk][y * Chunk + x % Chunk];
    }

    void Level::Set(int x, int y, char tile)
    {
        if (x < 0 || y < 0 || x >= Columns || y >= Rows || !Brushes.contains(tile))
            throw std::runtime_error("Invalid woodland tile or cell");
        strips[x / Chunk][y * Chunk + x % Chunk] = tile;
    }

    auto Level::Find(char tile) const -> Point
    {
        for (int y = 0; y < Rows; ++y)
            for (int x = 0; x < Columns; ++x)
                if (Get(x, y) == tile) return Foot(x, y);
        return {-1, -1};
    }

    auto Level::Count(char tile) const -> int
    {
        int count{};
        for (const auto& strip : strips) count += int(std::ranges::count(strip, tile));
        return count;
    }

    auto Level::Serialize() const -> Text::String
    {
        Text::String text("MOSSLIGHT 1\n");
        for (int y = 0; y < Rows; ++y)
        {
            for (int x = 0; x < Columns; ++x) text.Append(Get(x, y));
            text.Append('\n');
        }
        return text;
    }

    auto Level::Parse(std::string_view text) -> Level
    {
        Level level;
        if (Line(text) != "MOSSLIGHT 1") throw std::runtime_error("Expected MOSSLIGHT 1");
        for (int y = 0; y < Rows; ++y)
        {
            const auto row = Line(text);
            if (row.size() != Columns) throw std::runtime_error("Expected 112 tiles per row");
            for (int x = 0; x < Columns; ++x) level.Set(x, y, row[x]);
        }
        if (!text.empty() || level.Count('P') != 1 || level.Count('H') != 1 || level.Count('*') > 64)
            throw std::runtime_error("Expected 18 rows, one fox, one shrine and at most 64 embers");
        const auto start = level.Find('P');
        if (start.y < Body || level.Get(start.x / Tile, (start.y - Body) / Tile) == '#')
            throw std::runtime_error("Fox spawn needs two clear cells");
        return level;
    }

    auto Level::Load(const IO::Path& path) -> Level { return Parse(Read(path).View()); }

    auto Level::LoadScene(const IO::Path& path) -> Level
    {
        const auto scene = Scene::Parse(Read(path).View());
        if (!scene) throw std::runtime_error(scene.error().CStr());
        return FromTiles(World::World(*scene).Extract(), true);
    }

    auto Level::FromTiles(const World::Snapshot& snapshot, bool playing) -> Level
    {
        Level level;
        for (const auto& item : snapshot.objects)
        {
            // Mesh IDs are the cooked tile palette, ordered like Brushes.
            // The orthographic editor uses bottom-centered cell coordinates
            // and Y up. Collision and terrain paint address cells from the top.
            const auto brush = item.mesh.value - 7501;
            const auto position = item.current.Translation();
            const auto x = std::round(position.X()), y = std::round(position.Y());
            const auto issue = [&](const char* reason) {
                if (playing) throw std::runtime_error(std::format("Mosslight object {} {}", item.id, reason));
            };
            if (brush >= Brushes.size() - 1)
            {
                issue("needs a tile mesh from 7501 through 7510");
                continue;
            }
            if (!(x >= 0 && y >= 0 && x < Columns && y < Rows))
            {
                issue("lies outside the 112 by 18 grid");
                continue;
            }
            auto translation = Math::AffineMatrix3D{};
            translation.SetTranslation(Math::Vector3D{position.X(), position.Y(), 0});
            if (translation != item.current) issue("requires translation in XY only");
            const auto row = Rows - 1 - int(y);
            if (level.Get(int(x), row) != '.') issue("shares a cell with another tile");
            level.Set(int(x), row, Brushes[brush]);
        }
        // Edits can temporarily remove a spawn, overlap cells or exceed
        // the pickup limit. Apply the same rules as the workshop before play.
        return playing ? Parse(level.Serialize().View()) : level;
    }

    void Level::Save(const IO::Path& path) const
    {
        const auto text = Serialize();
        (void)Parse(text.View());
        IO::LocalFileSystem fs;
        if (auto result = IO::WriteAllTextAtomic(fs, path, text.View()); !result)
            throw std::runtime_error(result.error().message.CStr());
    }

    auto ReadReplay(const IO::Path& path) -> Replay
    {
        const auto file = Read(path);
        auto text = file.View();
        if (Line(text) != "MOSSLIGHT RUN 1") throw std::runtime_error("Invalid replay version");
        Replay result;
        while (!text.empty())
        {
            const auto line = Line(text);
            unsigned ticks{};
            const auto end = line.data() + line.size();
            const auto [p, ec] = std::from_chars(line.data(), end, ticks);
            if (ec != std::errc{} || end - p != 3 || !ticks || ticks > 72000 - result.Size() || p[0] != ' ' ||
                !std::string_view("LR.").contains(p[1]) || (p[2] != 'J' && p[2] != '.'))
                throw std::runtime_error("Expected a replay duration, direction and jump button");
            for (unsigned i = 0; i < ticks; ++i) result.PushBack({(p[1] == 'R') - (p[1] == 'L'), p[2] == 'J'});
        }
        if (!result.Size()) throw std::runtime_error("Empty replay");
        return result;
    }

    Game::Game(const Level& level) : m_level(level), m_gate(level.Find('H'))
    {
        m_runner = m_ecs.Spawn(Runner{});
        for (int y = 0; y < Rows; ++y)
            for (int x = 0; x < Columns; ++x)
            {
                const auto p = Foot(x, y);
                if (level.Get(x, y) == '*')
                {
                    if (m_embers.Size() == 64) throw std::runtime_error("Too many embers");
                    m_embers.PushBack(m_ecs.Spawn(Wisp{{p.x, p.y - 9}, unsigned(m_embers.Size()), true}));
                }
                if (level.Get(x, y) == '~') m_ledges.PushBack({p.x, p.y - Tile});
            }
        Reset();
    }

    void Game::Reset()
    {
        m_tick = m_next = 0;
        m_motes = {};
        auto& hero = m_ecs.GetMutable<Runner>(m_runner);
        hero = {};
        hero.spawn = hero.foot = m_level.Find('P');
        for (const auto id : m_embers) m_ecs.GetMutable<Wisp>(id).lit = true;
    }

    auto Game::Count() const -> int { return std::popcount(Hero().collected); }
    auto Game::Offset() const -> int { return 32 - std::abs(int(m_tick % 256) - 128) / 2; }

    void Game::Burst(Point p, unsigned color, int count)
    {
        while (count--)
        {
            auto& m = m_motes[m_next++ % m_motes.size()];
            const unsigned v = (m_next * 48271u + m_tick * 2311u) * 2654435761u;
            m = {p.x * 64, p.y * 64, int(v >> 24) / 2 - 64, -int((v >> 16) & 127), 18 + int(v % 28), color};
        }
    }

    auto Game::Solid(Point p) const -> bool
    {
        if (p.x < Half || p.x > Width - Half || p.y < Body) return true;
        for (int y = Cell(p.y - Body); y <= Cell(p.y - 1); ++y)
            for (int x = Cell(p.x - Half); x <= Cell(p.x + Half - 1); ++x)
                if (m_level.Get(x, y) == '#') return true;
        return false;
    }

    // One-way branches and slopes only catch a crossing foot. Full tiles
    // also block horizontal motion and upward head movement in Solid().
    auto Game::Surface(int x, int low, int high) const -> int
    {
        int best = Height + 64;
        for (int row = Cell(low); row <= Cell(high); ++row)
            for (int col = Cell(x - Half); col <= Cell(x + Half - 1); ++col)
            {
                const char tile = m_level.Get(col, row);
                int y = row * Tile;
                if (tile == '/') y += Tile - std::clamp(x + Half - col * Tile, 0, Tile);
                else if (tile == '\\') y += std::clamp(x - Half - col * Tile, 0, Tile);
                else if (tile != '#' && tile != '=') continue;
                if (y >= low && y <= high) best = std::min(best, y);
            }
        for (const auto p : m_ledges)
            if (p.y >= low && p.y <= high && std::abs(x - p.x - Offset()) < 24 + Half) best = std::min(best, p.y);
        return best;
    }

    auto Game::Step(Action action) -> Cue
    {
        if (action.restart) { Reset(); return Cue::None; }
        auto& h = m_ecs.GetMutable<Runner>(m_runner);
        const int old = Offset();
        ++m_tick;
        for (auto& m : m_motes)
            if (m.life > 0) { m.x += m.vx; m.y += m.vy; m.vy += 4; --m.life; }
        if (h.won) return Cue::None;
        if (h.flash) --h.flash;
        if (h.hint) --h.hint;
        if (h.grounded)
            for (const auto p : m_ledges)
                if (p.y == h.foot.y && std::abs(h.foot.x - p.x - old) < 24 + Half)
                {
                    const Point next{h.foot.x + Offset() - old, h.foot.y};
                    if (!Solid(next)) h.foot = next;
                    break;
                }

        Cue cue{};
        if (action.jump && !h.held) h.buffer = 13;
        if (h.grounded) h.grace = 11;
        if (h.buffer && h.grace)
        {
            h.buffer = h.grace = 0;
            h.vy = -1005; // Clear a four-tile branch at full height.
            h.ry = 0;
            h.grounded = false;
            ++h.jumps;
            Burst(h.foot, 0xf3d68b, 7);
            cue = Cue::Jump;
        }
        if (!action.jump && h.held && h.vy < -380) h.vy = -380;
        h.held = action.jump;
        if (h.grace) --h.grace;
        if (h.buffer) --h.buffer;

        // Bounded integer subpixels and one-pixel sweeps keep collision
        // results identical across host frame rates and architectures.
        const int speed = std::clamp(action.axis, -1, 1) * 384;
        if (speed) h.direction = speed > 0 ? 1 : -1;
        const int accel = h.grounded ? 48 : 25;
        h.vx += std::clamp(speed - h.vx, -accel, accel);
        h.rx += h.vx;
        while (std::abs(h.rx) >= 256)
        {
            const int step = h.rx > 0 ? 1 : -1;
            Point next{h.foot.x + step, h.foot.y};
            if (h.grounded)
            {
                const int surface = Surface(next.x, next.y - 1, next.y + 1);
                if (surface <= next.y + 1) next.y = surface;
            }
            if (Solid(next)) { h.rx = h.vx = 0; break; }
            h.foot = next;
            h.rx -= 256 * step;
            if (h.grounded && ++h.stride % 26 == 0)
            {
                Burst(h.foot, 0xd8b377, 3);
                cue = Cue::Step;
            }
        }
        const bool grounded = h.grounded;
        h.grounded = false;
        h.vy = std::min(1300, h.vy + 29);
        h.ry += h.vy;
        const int dy = h.ry / 256;
        h.ry -= dy * 256;
        const int floor = Surface(h.foot.x, h.foot.y, h.foot.y + std::max(dy, 0));
        if (h.vy >= 0 && floor <= h.foot.y + dy && floor <= Height)
        {
            if (!grounded && h.vy > 340)
            {
                Burst(h.foot, 0xc3bb6a, 8);
                cue = Cue::Land;
            }
            h.grounded = true;
            h.foot.y = floor;
            h.vy = h.ry = 0;
        }
        else
            for (int i = 0; i < std::abs(dy); ++i)
            {
                Point next{h.foot.x, h.foot.y + (dy > 0 ? 1 : -1)};
                if (Solid(next)) { h.vy = h.ry = 0; break; }
                h.foot = next;
            }

        bool hurt = h.foot.y > Height + 24;
        for (int x = Cell(h.foot.x - 4); x <= Cell(h.foot.x + 4); ++x)
        {
            const auto row = Cell(h.foot.y - 1);
            const auto tile = m_level.Get(x, row);
            hurt |= tile == '^' && h.foot.y > row * Tile + 7;
            if (tile == 'C' && h.checkpoint != x && h.grounded)
            {
                h.spawn = Foot(x, row);
                h.checkpoint = x;
                Burst(h.foot, 0x7affec, 20);
                cue = Cue::Lantern;
            }
        }
        if (hurt)
        {
            h.foot = h.spawn;
            h.vx = h.vy = h.rx = h.ry = h.buffer = h.grace = 0;
            h.grounded = false;
            h.flash = 45;
            ++h.deaths;
            Burst(h.foot, 0xff6d49, 18);
            return Cue::Thorns;
        }
        for (const auto id : m_embers)
        {
            auto& w = m_ecs.GetMutable<Wisp>(id);
            if (!w.lit || !Near({h.foot.x, h.foot.y - 10}, w.position, 14, 18)) continue;
            w.lit = false;
            h.collected |= UInt64{1} << w.index;
            Burst(w.position, 0xffcb49, 24);
            cue = Cue::Ember;
        }
        if (Near(h.foot, m_gate, 16, 23))
        {
            if (Count() != int(m_embers.Size())) h.hint = 240;
            else
            {
                h.won = true;
                Burst(m_gate, 0xffdfa1, 65);
                cue = Cue::Home;
            }
        }
        return cue;
    }
}

#pragma once

#include "Game.hpp"

#include <algorithm>
#include <cmath>

namespace Moss
{
    // Camera transforms use the same integer origins for picking, rendering
    // and tile edges. A zoom step changes the virtual pixel extent.
    struct Camera
    {
        int x{}, y{}, width{512}, height{288};
        void Follow(int left, int top, bool zoom)
        {
            width = zoom ? 384 : 512;
            height = zoom ? 216 : 288;
            x = std::clamp(left, 0, Width - width);
            y = std::clamp(top, 0, Height - height);
        }

        auto Pick(float u, float v, int w, int h) const -> Point
        {
            if (!w || !h) return {-1, -1};
            const float scale = std::min(float(w) / width, float(h) / height);
            const int a = int(std::floor((u - w * .5f) / scale + width * .5f));
            const int b = int(std::floor((v - h * .5f) / scale + height * .5f));
            if (a < 0 || a >= width || b < 0 || b >= height) return {-1, -1};
            return {(a + x) / Tile, (b + y) / Tile};
        }
    };

    class Workshop
    {
    public:
        explicit Workshop(const Level& level) : m_level(level) { m_history[0] = level; }
        auto Map() const -> const Level& { return m_level; }
        auto Revision() const -> unsigned { return m_revision; }
        void Paint(Point cell, char tile)
        {
            if (cell.x < 0 || cell.y < 0 || cell.x >= Columns || cell.y >= Rows) return;
            if (m_previous.x < 0) m_previous = cell;
            const auto start = m_previous;
            const int dx = cell.x - start.x, dy = cell.y - start.y;
            const int steps = std::max({std::abs(dx), std::abs(dy), 1});
            for (int i = 1; i <= steps; ++i)
            {
                const int x = start.x + dx * i / steps, y = start.y + dy * i / steps;
                const auto before = m_level.Get(x, y);
                if (before == tile || before == 'P' || before == 'H') continue;
                if (tile == '*' && m_level.Count('*') == 64) continue;
                if (tile == 'P' || tile == 'H')
                {
                    const auto prev = m_level.Find(tile);
                    m_level.Set(prev.x / Tile, prev.y / Tile - 1, '.');
                }
                m_level.Set(x, y, tile);
                ++m_revision;
            }
            m_previous = cell;
        }

        void Commit()
        {
            m_previous = {-1, -1};
            if (m_level == m_history[m_cursor]) return;
            if (m_cursor + 1 == m_history.size())
            {
                for (UIntSize i = 1; i < m_history.size(); ++i) m_history[i - 1] = m_history[i];
                --m_cursor;
            }
            m_history[++m_cursor] = m_level;
            m_end = m_cursor;
        }

        void History(bool redo)
        {
            Commit();
            if ((redo && m_cursor == m_end) || (!redo && !m_cursor)) return;
            m_level = m_history[redo ? ++m_cursor : --m_cursor];
            ++m_revision;
        }

    private:
        Level m_level;
        std::array<Level, 33> m_history;
        UIntSize m_cursor{}, m_end{};
        Point m_previous{-1, -1};
        unsigned m_revision{};
    };
}

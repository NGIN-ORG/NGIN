#pragma once

#include "Workshop.hpp"

namespace Moss
{
    struct Screen
    {
        Camera camera;
        Point brush{};
        char tile{'#'};
        bool editing{}, paused{}, muted{}, pad{}, hidden{};
        bool unshadowed{}, flatNormals{}, unlit{}; // Controlled comparisons in --verify.
        std::string_view message;
    };

    struct Mark
    {
        int x, y, w, h;
        unsigned tint;
    };

    class Ink
    {
    public:
        void Draw(const Game& game, const Level& level, const Screen& screen);
        [[nodiscard]] auto Marks() const -> const auto& { return m_marks; }
    private:
        Containers::Vector<Mark> m_marks;
        int m_w{}, m_h{};
        void Box(int x, int y, int w, int h, unsigned rgb, unsigned alpha = 255);
        void Card(int x, int y, int w, int h);
        void Label(int x, int y, std::string_view text, unsigned rgb, int scale = 1);
    };
}

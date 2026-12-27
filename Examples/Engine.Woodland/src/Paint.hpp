#pragma once

#include "Game.hpp"

namespace Moss
{
    // One upload of five independent parallax planes, terrain and its
    // normal/occluder mask. The source maps are in logical pixel space.
    class Scenery
    {
    public:
        static constexpr int Planes = 7;
        explicit Scenery(const Level& level);
        void Repaint(const Level& level, const Level& previous);
        [[nodiscard]] auto Pixels() const -> const auto& { return m_pixels; }

    private:
        Containers::Vector<UInt32> m_pixels;
        void Ground(const Level& level, int begin, int end);
    };
}

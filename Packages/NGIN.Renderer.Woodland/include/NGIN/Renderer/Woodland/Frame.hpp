#pragma once

#include "Types.hpp"
#include <array>
#include <span>

namespace NGIN::Renderer::Woodland
{
    // Borrowed snapshot. The consumer must finish copying before the next extraction.
    struct Sprite
    {
        Vec3 position;
        float radius;
        Vec3 color;
        float kind;
    };

    struct Glyph
    {
        float x, y, width, height;
        unsigned bits, tail, rgb;
        float opacity;
    };

    struct AmberLight
    {
        Vec3 position{};
        float intensity{};
    };

    struct LanternLight
    {
        Vec3 position{};
        Vec3 tint{}; // Linear RGB. Empty slots emit no light.
    };

    using Lanterns = std::array<LanternLight,32>;

    struct Frame
    {
        Vec3 eye, forward;
        float seconds, sunlight, wind, fov;
        bool shadows;
        AmberLight amber;
        std::span<const Sprite> sprites;
        std::span<const Glyph> hud;
        bool culling = true;
        Lanterns lamps{};
        bool indirect = true;
        unsigned debug{};
    };
}

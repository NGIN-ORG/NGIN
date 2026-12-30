#pragma once

#include "Types.hpp"
#include <array>
#include <string>
#include <string_view>

namespace NGIN::Renderer::Woodland::Diagnostics
{
    struct Camera
    {
        Vec3 eye, direction;
        float halfFovTangent, daylight, speed;
    };

    // One second of display frames per shot. The middle frame also has
    // scene-linear, ownership, motion and depth planes.
    inline constexpr unsigned Frames = 24, Poster = Frames / 2;
    inline constexpr std::array Shots{"bark", "backlight", "stand", "canopy", "vista"};
    inline constexpr std::string_view Version = "BriarDiagnostics-1";

    inline auto ClipFrame(unsigned frame) -> std::string
    {
        return "frame-" + std::to_string(frame + 1000).substr(1) + ".ppm";
    }

    inline auto Header(unsigned width, unsigned height, std::string_view format) -> std::string
    {
        const auto size = std::to_string(width) + " " + std::to_string(height);
        return std::string(format) + "\n" + size + (format == "P6" ? "\n255\n" : "\n-1.0\n");
    }
}

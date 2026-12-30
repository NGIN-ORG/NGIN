#pragma once

#include <array>
#include <span>
#include <vector>

namespace NGIN::Renderer::Interior
{
    // One read-only uint4 buffer for Software.hlsli. Hit indices address
    // the original triangle order, with the translating mesh after the room.
    using SoftwareWord = std::array<unsigned, 4>;
    auto BuildSoftware(std::span<const std::array<float, 3>> room, std::span<const std::array<float, 3>> cart = {})
        -> std::vector<SoftwareWord>;
}

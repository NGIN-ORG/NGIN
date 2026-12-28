#pragma once

#include <array>
#include <cstdint>

namespace NGIN::Editor
{
    enum class PreviewView : unsigned { Lit, Normals, Materials, Distance, Levels };

    struct PreviewDiagnostics
    {
        std::uint64_t cells{}, detailCells{}, trees{}, triangles{}, arenaBytes{}, uploadBytes{}, missed{};
        double gpuUs{-1}; // Negative when timestamps are unavailable.
    };

    struct PreviewRay
    {
        std::array<double,3> origin, direction; // Unit length, world coordinates.
    };

    struct PreviewHit
    {
        std::uint64_t object{}; // Authoring ID. Zero on a miss.
        std::array<double,3> position{};
        std::uint64_t tree{}; // Optional explicit tree placement ID.
    };

    using PreviewPick = bool (*)(void* context, const PreviewRay&, PreviewHit&) noexcept;
}

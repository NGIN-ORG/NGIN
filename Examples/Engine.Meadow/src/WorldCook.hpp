#pragma once

#include "BakedWorld.hpp"
#include <stop_token>

namespace NGIN::Scene
{
    struct Landscape;
}

namespace Meadow
{
    struct CookSettings
    {
        unsigned workers{4}, budgetMiB{2048};
        std::stop_token cancel;
    };

    struct CookReport
    {
        std::uint64_t digest{}, publishedBytes{}, newBytes{};
        unsigned evaluated{}, reused{}, chunks{};
    };

    [[nodiscard]] auto RevisionOf(const NGIN::Scene::Landscape& edits, bool reach, std::uint64_t assets)
        -> WorldRevision;

    // The existing index, if any, must describe the same world and extent.
    // Publish only after validating the exact bytes with the runtime reader.
    [[nodiscard]] auto CookWorld(const std::filesystem::path& output, const NGIN::Scene::Landscape& edits,
                                 bool reach, std::uint64_t assets, CookSettings settings = {}) -> CookReport;
}

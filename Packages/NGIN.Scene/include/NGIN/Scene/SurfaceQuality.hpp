#pragma once

#include <string_view>

namespace NGIN::Scene
{
    // Transport-specific controls are optional. A legacy document inherits
    // the selected provider's defaults without acquiring a new dependency.
    enum class SurfaceModel : unsigned { Default, Patches, Atlas };
    enum class SurfaceFilter : unsigned { Original, Spatial, Stable };
    inline constexpr std::string_view SurfaceFilters[]{"original", "spatial", "stable"};

    struct SurfaceQuality
    {
        SurfaceModel model{};
        SurfaceFilter filter{SurfaceFilter::Stable};
        unsigned rays{4}, history{96};
        bool settle{};
        unsigned batches{8}, slices{8};
        constexpr bool operator==(const SurfaceQuality&) const = default;

        [[nodiscard]] constexpr auto Valid() const -> bool
        {
            if (model == SurfaceModel::Default) return *this == SurfaceQuality{};
            if (model == SurfaceModel::Patches)
                return filter <= SurfaceFilter::Stable && rays >= 1 && rays <= 64 && history >= 8 &&
                       history <= 96 && batches == 8 && slices == 8;
            return model == SurfaceModel::Atlas && batches >= 1 && batches <= 256 && slices >= 1 &&
                   slices <= 32 && !(slices & (slices - 1)) && rays == 4 && history == 96 &&
                   filter == SurfaceFilter::Stable && !settle;
        }
    };
}

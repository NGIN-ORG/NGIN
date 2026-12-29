#pragma once

namespace NGIN::Scene
{
    enum class ToneMapper : unsigned { Classic, Interior, AgX, ACES2, Neutral };

    // Authored values only. Exposure history belongs to an individual view.
    struct PostProcessing
    {
        ToneMapper tone{ToneMapper::Classic};
        float ev{}; // stops relative to the camera's base exposure
        bool automatic{}, centerWeighted{true};
        float minEV{-3}, maxEV{2}, speedUp{3}, speedDown{1};
        float lowPercent{10}, highPercent{90}, deadband{.1f};
        float temperature{6500}, tint{}, contrast{1}, saturation{1};
        float bloom{}, vignette{}; // zero disables the effect

        auto operator==(const PostProcessing&) const -> bool = default;

        [[nodiscard]] auto Valid() const -> bool
        {
            return tone <= ToneMapper::Neutral && ev >= -4 && ev <= 4 &&
                   minEV >= -12 && minEV <= maxEV && maxEV <= 12 &&
                   speedUp >= .05f && speedUp <= 20 && speedDown >= .05f && speedDown <= 20 &&
                   lowPercent >= 0 && highPercent <= 100 && highPercent - lowPercent >= 1 &&
                   deadband >= 0 && deadband <= 2 && temperature >= 2000 && temperature <= 12000 &&
                   tint >= -1 && tint <= 1 && contrast >= 0 && contrast <= 2 &&
                   saturation >= 0 && saturation <= 2 && bloom >= 0 && bloom <= 1 &&
                   vignette >= 0 && vignette <= 1;
        }
    };
}

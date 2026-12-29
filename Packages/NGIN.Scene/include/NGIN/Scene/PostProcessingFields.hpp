#pragma once

#include <NGIN/Scene/PostProcessing.hpp>
#include <array>
#include <string_view>

namespace NGIN::Scene
{
    inline constexpr std::array<std::string_view, 5> ToneNames{"classic", "interior", "agx", "aces2", "neutral"};

    // Keep scene JSON and editor command arguments on the same numeric contract.
    // Check bounds before narrowing authored numbers to the renderer's floats.
    struct PostField
    {
        std::string_view key;
        float PostProcessing::*member;
        double low, high;
        std::string_view description;
    };

    inline constexpr std::array<PostField, 14> PostFields{{
        {"ev", &PostProcessing::ev, -4, 4, "Exposure compensation in stops"},
        {"minEV", &PostProcessing::minEV, -12, 12, "Minimum automatic exposure in stops"},
        {"maxEV", &PostProcessing::maxEV, -12, 12, "Maximum automatic exposure in stops"},
        {"speedUp", &PostProcessing::speedUp, .05, 20, "Adaptation to brighter light in stops per second"},
        {"speedDown", &PostProcessing::speedDown, .05, 20, "Adaptation to darker light in stops per second"},
        {"lowPercent", &PostProcessing::lowPercent, 0, 99, "Lower metering percentile"},
        {"highPercent", &PostProcessing::highPercent, 1, 100, "Upper metering percentile"},
        {"deadband", &PostProcessing::deadband, 0, 2, "Metering deadband in stops"},
        {"temperature", &PostProcessing::temperature, 2000, 12000, "White balance in kelvin"},
        {"tint", &PostProcessing::tint, -1, 1, "White balance tint"},
        {"contrast", &PostProcessing::contrast, 0, 2, "Contrast"},
        {"saturation", &PostProcessing::saturation, 0, 2, "Saturation"},
        {"bloom", &PostProcessing::bloom, 0, 1, "Bloom strength"},
        {"vignette", &PostProcessing::vignette, 0, 1, "Vignette strength"}
    }};
}

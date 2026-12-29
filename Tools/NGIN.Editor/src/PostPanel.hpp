#pragma once

#include <NGIN/Scene/PostProcessingFields.hpp>
#include <string_view>

namespace NGIN::Editor
{
    // Buttons and sliders share their labels, tooltips and command bindings across
    // docked and floating inspectors. A slider previews one field until release.
    enum class PostItem : unsigned
    {
        Natural, Canopy, Night, AgX, ACES2, Neutral, Classic, Interior,
        Manual, Automatic, Freeze, Center, Uniform, Normal, Histogram, FalseColor, Calibration, Reset,
        Exposure, Temperature, Tint, Contrast, Saturation, Bloom, Vignette,
        MinEV, MaxEV, SpeedUp, SpeedDown, LowPercent, HighPercent, Deadband
    };

    struct PostButton
    {
        std::string_view label, hint, arguments, command{"scene.setPostProcessing"};
    };

    inline constexpr PostButton PostButtons[]{
        {"Natural", "AgX with neutral grading", R"({"tone":"agx","contrast":1,"saturation":1,"bloom":0,"vignette":0,"temperature":6500,"tint":0})"},
        {"Canopy", "AgX with stronger contrast and saturation", R"({"tone":"agx","contrast":1.08,"saturation":1.05,"bloom":0,"vignette":0,"temperature":6500,"tint":0})"},
        {"Night", "ACES 2 with subtle bloom", R"({"tone":"aces2","contrast":1,"saturation":1,"bloom":0.05,"vignette":0,"temperature":6500,"tint":0})"},
        {"AgX", "AgX tone mapping", R"({"tone":"agx"})"},
        {"ACES 2", "ACES 2 tone mapping", R"({"tone":"aces2"})"},
        {"Neutral", "Neutral tone mapping", R"({"tone":"neutral"})"},
        {"Classic", "Original outdoor curve", R"({"tone":"classic"})"},
        {"Interior", "Original indoor curve", R"({"tone":"interior"})"},
        {"Manual", "Use a fixed exposure", R"({"automatic":false})"},
        {"Auto", "Adapt exposure to scene brightness", R"({"automatic":true})"},
        {"Freeze", "Hold the adapted exposure in this view", "{}", "view.freezeExposure"},
        {"Center", "Favor the center of the image when metering", R"({"centerWeighted":true})"},
        {"Uniform", "Weight all pixels equally when metering", R"({"centerWeighted":false})"},
        {"Image", "Return to the normal preview", R"({"mode":"none"})", "view.postDebug"},
        {"Histogram", "Show the distribution of brightness", R"({"mode":"histogram"})", "view.postDebug"},
        {"False color", "Inspect brightness with false colors", R"({"mode":"falseColor"})", "view.postDebug"},
        {"Calibration", "Check the tone curve on a reference chart", R"({"mode":"calibration"})", "view.postDebug"},
        {"Reset all", "Restore the scene's default post processing", "{}", "scene.resetPostProcessing"}
    };
    static_assert(sizeof(PostButtons) / sizeof(PostButton) == unsigned(PostItem::Exposure));

    consteval auto PostFieldFor(std::string_view key) -> Scene::PostField
    {
        for (auto field : Scene::PostFields)
            if (field.key == key) return field;
        throw "Unknown post-processing field";
    }

    struct PostSlider : Scene::PostField
    {
        std::string_view label, unit;
        double step;
    };

    inline constexpr PostSlider PostSliders[]{
        {PostFieldFor("ev"), "Exposure", " EV", .05},
        {PostFieldFor("temperature"), "Temperature", " K", 50},
        {PostFieldFor("tint"), "Tint", "", .01},
        {PostFieldFor("contrast"), "Contrast", "", .01},
        {PostFieldFor("saturation"), "Saturation", "", .01},
        {PostFieldFor("bloom"), "Bloom", "", .005},
        {PostFieldFor("vignette"), "Vignette", "", .01},
        {PostFieldFor("minEV"), "Minimum", " EV", .1},
        {PostFieldFor("maxEV"), "Maximum", " EV", .1},
        {PostFieldFor("speedUp"), "Into light", " EV/s", .05},
        {PostFieldFor("speedDown"), "Into dark", " EV/s", .05},
        {PostFieldFor("lowPercent"), "Low percentile", "%", 1},
        {PostFieldFor("highPercent"), "High percentile", "%", 1},
        {PostFieldFor("deadband"), "Deadband", " EV", .01}
    };
    static_assert(sizeof(PostSliders) / sizeof(PostSlider) == unsigned(PostItem::Deadband) - unsigned(PostItem::Exposure) + 1);

    constexpr auto Slider(PostItem item) -> const PostSlider&
    {
        return PostSliders[unsigned(item) - unsigned(PostItem::Exposure)];
    }

    constexpr auto PostSection(PostItem item) -> std::string_view
    {
        using enum PostItem;
        switch (item)
        {
        case Natural: return "Looks";
        case AgX: return "Tone mapping";
        case Manual: return "Exposure";
        case Temperature: return "Color and effects";
        case Normal: return "Preview only";
        default: return {};
        }
    }
}

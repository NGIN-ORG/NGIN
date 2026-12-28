#pragma once

#include <NGIN/Scene/Document.hpp>
#include <algorithm>
#include <cmath>

namespace NGIN::Editor
{
    // Use the same linear RGB values as the numeric fields. Retain the last
    // hue on the neutral axis so it can be chosen before adding saturation.
    struct TintPicker
    {
        float hue{}, saturation{}, value{1};

        void Read(Scene::Tint tint)
        {
            const auto [r, g, b, alpha] = tint.channels;
            value = std::max({r, g, b});
            const float chroma = value - std::min({r, g, b});
            saturation = value == 0 ? 0 : chroma / value;
            if (chroma == 0) return;
            const float sector = r == value ? (g - b) / chroma :
                                 g == value ? 2 + (b - r) / chroma : 4 + (r - g) / chroma;
            const float angle = sector / 6;
            if (angle == 0 && hue == 1) return;
            hue = angle < 0 ? 1 + angle : angle;
        }

        [[nodiscard]] auto Sample(float opacity) const -> Scene::Tint
        {
            const auto channel = [&](float offset) {
                const auto k = std::fmod(hue * 6 + offset, 6.f);
                return value * (1 - saturation * std::clamp(std::min(k, 4.f - k), 0.f, 1.f));
            };
            return {{channel(5), channel(3), channel(1), opacity}};
        }
    };
}

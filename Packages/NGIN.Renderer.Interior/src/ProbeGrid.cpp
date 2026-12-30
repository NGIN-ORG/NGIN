#include "ProbeGrid.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace NGIN::Renderer::Interior
{
    auto ProbeGrid::Update(std::span<const NGIN::Scene::Light> lights, unsigned budget) -> bool
    {
        if (lights.size() > Capacity || budget > Capacity)
            throw std::invalid_argument("Invalid probe light count or budget");

        std::array<NGIN::Scene::Light, Capacity> sorted;
        unsigned n = 0;
        if (budget)
            for (const auto& light : lights)
                if (light.enabled && light.intensity > 0)
                    sorted[n++] = light;
        std::span list(sorted.data(), n);
        std::ranges::sort(list, {}, &NGIN::Scene::Light::id);
        if (budget == limit && std::ranges::equal(active, list))
            return false;
        limit = budget;
        active.assign(list.begin(), list.end());
        peak = clipped = used = 0;
        packet.masks = {};
        if (!n)
            return true;
        for (unsigned i = 0; i < n; ++i)
        {
            const auto& l = active[i];
            const auto& p = l.position;
            const auto& d = l.direction;
            auto color = l.color;
            for (float& c : color)
                c *= l.intensity;
            const auto cosine = [](float angle) { return std::cos(angle * .01745329252f); };
            const float length = l.spot ? std::hypot(d[0], d[1], d[2]) : 1;
            packet.sources[4 * i] = {p[0], p[1], p[2], l.range};
            packet.sources[4 * i + 1] = {color[0], color[1], color[2], l.radius};
            packet.sources[4 * i + 2] = {d[0] / length, d[1] / length, d[2] / length, l.spot ? cosine(l.outer) : -1.f};
            packet.sources[4 * i + 3] = {cosine(l.inner), 0, 0, 0};
        }
        struct Candidate
        {
            float power;
            unsigned index;
        };
        std::array<Candidate, Capacity> candidates;
        std::array<bool, Capacity> present{};
        for (unsigned j = 0; j < Cells; ++j)
        {
            const Vec center{-3.75f + 1.5f * (j % 9), .75f + 1.5f * ((j / 9) % 3), -6.25f + 1.5f * (j / 27)};
            unsigned count = 0;
            for (unsigned i = 0; i < n; ++i)
            {
                const auto& l = active[i];
                float distance2 = 0, nearest2 = 0;
                for (unsigned k = 0; k < 3; ++k)
                {
                    float d = std::abs(l.position[k] - center[k]);
                    distance2 += d * d;
                    d = std::max(0.f, d - .75f);
                    nearest2 += d * d;
                }
                if (nearest2 >= l.range * l.range)
                    continue;
                // With a user-imposed cap favour bright nearby emitters.
                // Full quality never clips, including when all lights overlap.
                const float energy = l.intensity * std::ranges::max(l.color);
                candidates[count++] = {energy / std::max(.01f, distance2 + l.radius * l.radius), i};
            }
            if (count > limit)
            {
                ++clipped;
                std::nth_element(candidates.begin(), candidates.begin() + limit, candidates.begin() + count,
                                 [](const Candidate& a, const Candidate& b) {
                                     return a.power == b.power ? a.index < b.index : a.power > b.power;
                                 });
                count = limit;
            }
            peak = std::max(peak, count);
            for (unsigned k = 0; k < count; ++k)
            {
                const unsigned i = candidates[k].index;
                packet.masks[j][i / 32] |= 1u << (i % 32);
                if (!present[i])
                    ++used;
                present[i] = true;
            }
        }
        return true;
    }
} // namespace NGIN::Renderer::Interior

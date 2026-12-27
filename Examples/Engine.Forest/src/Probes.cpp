#include "Probes.hpp"
#include <array>
#include <stdexcept>

namespace Forest
{
    namespace
    {
        // Approximate surface coverage in one-metre cells. Use rest-pose
        // area so splitting a triangle or changing wind does not add a wall.
        struct Bin
        {
            Vec3 reflectance{};
            float coverage{};
        };
        constexpr unsigned Side = 72, Height = 32, Count = Side * Side * Height;
        auto Index(Vec3 p) -> unsigned
        {
            const int x = int(std::floor(p.x)) + 36;
            const int z = int(std::floor(p.z)) + 36;
            const int y = int(std::floor(p.y)) + 10;
            if (unsigned(x) >= Side || unsigned(z) >= Side || unsigned(y) >= Height) return Count;
            return x + Side * (z + y * Side);
        }

        auto Length(Vec3 v) -> float { return std::sqrt(v.x*v.x + v.y*v.y + v.z*v.z); }

        void Splat(std::span<Bin> bins, const Vertex& a, const Vertex& b, const Vertex& c)
        {
            if (a.material == 11 || a.material == 12) return; // Local lights and water are shaded separately.
            const auto u = b.position - a.position, v = c.position - a.position;
            const float area = .5f * Length(Cross(u,v));
            if (area < .00001f) return;
            const float longest = std::max({Length(u), Length(v), Length(u-v)});
            const auto count = unsigned(std::clamp(std::ceil(longest * 2), 1.f, 64.f));
            const float density = a.material == 2 ? .29f :
                                  a.material == 3 || a.material == 5 || a.material == 13 ? .08f : 1.f;
            const float weight = area * density * 2 / float(count * (count + 1));
            const auto channel = [&](unsigned shift) {
                const auto tint = float((a.tint >> shift) & 255) / 255;
                return tint * tint * weight;
            };
            const Vec3 tint{channel(0), channel(8), channel(16)};
            for (unsigned j = 0; j < count; ++j)
                for (unsigned i = 0; i < count-j; ++i)
                {
                    const auto p = a.position + (u * (i + 1.f/3) + v * (j + 1.f/3)) * (1.f/count);
                    const auto index = Index(p);
                    if (index == Count) continue;
                    auto& bin = bins[index];
                    bin.reflectance = bin.reflectance + tint;
                    bin.coverage += weight;
                }
        }

        auto Sample(std::span<const Bin> bins, Vec3 origin, std::span<const Vec3> rays) -> Probe
        {
            Probe result;
            float skyWeight = 0;
            for (const auto ray : rays)
            {
                float throughput = 1;
                // The first step avoids gathering the receiving surface.
                // Integrate each cell at most once, even at grazing angles.
                unsigned last = Index(origin);
                for (unsigned s = 1; s <= 14; ++s)
                {
                    const auto index = Index(origin + ray * (.4f + .8f * s));
                    if (index == Count) break;
                    if (index == last) continue;
                    last = index;
                    const auto& bin = bins[index];
                    if (!bin.coverage) continue;
                    const float intercepted = throughput * bin.coverage;
                    const float falloff = 1.f / (1.f + .018f * s * s);
                    result.bounce = result.bounce + bin.reflectance * (falloff * intercepted);
                    throughput -= intercepted;
                    if (throughput < .01f) break;
                }
                const float weight = std::max(0.f,ray.y);
                skyWeight += weight;
                result.openness += weight * throughput;
            }
            result.openness /= skyWeight;
            result.bounce = result.bounce * (1.f / float(rays.size()));
            return result;
        }
    }

    auto BakeProbes(std::span<const Vertex> corners) -> NGIN::Containers::Vector<Probe>
    {
        if (corners.size() % 3) throw std::invalid_argument("Incomplete probe source triangle");
        NGIN::Containers::Vector<Bin> bins;
        bins.Reserve(Count);
        for (unsigned i = 0; i < Count; ++i) bins.PushBack(Bin{});
        for (std::size_t i = 0; i < corners.size(); i += 3)
            Splat(std::span(bins), corners[i], corners[i+1], corners[i+2]);
        for (auto& bin : bins)
            if (bin.coverage)
            {
                bin.reflectance = bin.reflectance * (1.f / bin.coverage);
                bin.coverage = std::min(bin.coverage, 1.f);
            }
        std::array<Vec3,48> rays;
        for (unsigned i = 0; i < rays.size(); ++i)
        {
            const float angle = 2.39996323f * i;
            const float y = (2 * i + 1.f) / rays.size() - 1.f;
            const float radius = std::sqrt(1 - y*y);
            rays[i] = {radius * std::cos(angle), y, radius * std::sin(angle)};
        }
        NGIN::Containers::Vector<Probe> probes;
        probes.Reserve(Probe::Count);
        for (unsigned y = 0; y < Probe::Height; ++y)
            for (unsigned z = 0; z < Probe::Side; ++z)
                for (unsigned x = 0; x < Probe::Side; ++x)
                {
                    const Vec3 center{x * 2.f - 24, y * 2.f - 3, z * 2.f - 24};
                    probes.PushBack(Sample(std::span(bins), center, rays));
                }
        return probes;
    }
}

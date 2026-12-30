#include "Probes.hpp"
#include <array>
#include <stdexcept>

namespace NGIN::Renderer::Woodland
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
        struct Field
        {
            int left, bottom, back;
            unsigned side, height;
            NGIN::Containers::Vector<Bin> bins;

            Field(int x, int y, int z, unsigned width, unsigned levels)
                : left(x), bottom(y), back(z), side(width), height(levels)
            {
                const auto count = side * side * height;
                bins.Reserve(count);
                for (unsigned i = 0; i < count; ++i) bins.PushBack(Bin{});
            }

            auto Index(Vec3 p) const -> unsigned
            {
                const int x = int(std::floor(p.x)) - left;
                const int z = int(std::floor(p.z)) - back;
                const int y = int(std::floor(p.y)) - bottom;
                if (unsigned(x) >= side || unsigned(z) >= side || unsigned(y) >= height) return unsigned(bins.Size());
                return x + side * (z + y * side);
            }
        };

        auto Length(Vec3 v) -> float { return std::sqrt(v.x*v.x + v.y*v.y + v.z*v.z); }

        template<class Corner>
        void Splat(Field& field, const Corner& a, const Corner& b, const Corner& c)
        {
            const auto material = a.material & SurfaceMask;
            // Local lamps, water and moving insects are shaded separately.
            if (material == 11 || material == 12 || (material >= 18 && material <= 20)) return;
            const auto u = b.position - a.position, v = c.position - a.position;
            const float area = .5f * Length(Cross(u,v));
            if (area < .00001f) return;
            const float longest = std::max({Length(u), Length(v), Length(u-v)});
            const auto count = unsigned(std::clamp(std::ceil(longest * 2), 1.f, 64.f));
            const float density = material == 2 ? .29f :
                                  material == 3 || material == 5 || material == 13 ? .08f : 1.f;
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
                    const auto index = field.Index(p);
                    if (index == field.bins.Size()) continue;
                    auto& bin = field.bins[index];
                    bin.reflectance = bin.reflectance + tint;
                    bin.coverage += weight;
                }
        }

        template<class Corner>
        void Rasterize(Field& field, std::span<const Corner> corners)
        {
            if (corners.size() % 3) throw std::invalid_argument("Incomplete probe source triangle");
            for (std::size_t i = 0; i < corners.size(); i += 3)
                Splat(field, corners[i], corners[i+1], corners[i+2]);
            for (auto& bin : field.bins)
                if (bin.coverage)
                {
                    bin.reflectance = bin.reflectance * (1.f / bin.coverage);
                    bin.coverage = std::min(bin.coverage, 1.f);
                }
        }

        template<unsigned Count>
        auto Rays() -> std::array<Vec3, Count>
        {
            std::array<Vec3, Count> rays;
            for (unsigned i = 0; i < Count; ++i)
            {
                const float angle = 2.39996323f * i;
                const float y = (2 * i + 1.f) / Count - 1.f;
                const float radius = std::sqrt(1 - y*y);
                rays[i] = {radius * std::cos(angle), y, radius * std::sin(angle)};
            }
            return rays;
        }

        auto Sample(const Field& field, Vec3 origin, std::span<const Vec3> rays, unsigned steps) -> Probe
        {
            Probe result;
            float skyWeight = 0;
            for (const auto ray : rays)
            {
                float throughput = 1;
                // The first step avoids gathering the receiving surface.
                // Integrate each cell at most once, even at grazing angles.
                unsigned last = field.Index(origin);
                for (unsigned s = 1; s <= steps; ++s)
                {
                    const auto index = field.Index(origin + ray * (.4f + .8f * s));
                    if (index == field.bins.Size()) break;
                    if (index == last) continue;
                    last = index;
                    const auto& bin = field.bins[index];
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
        Field field{-44, -10, -44, 88, 32};
        Rasterize(field, corners);
        static const auto rays = Rays<48>();
        NGIN::Containers::Vector<Probe> probes;
        probes.Reserve(Probe::Count);
        for (unsigned y = 0; y < Probe::Height; ++y)
            for (unsigned z = 0; z < Probe::Side; ++z)
                for (unsigned x = 0; x < Probe::Side; ++x)
                {
                    const Vec3 center{x * 2.f - 31, y * 2.f - 3, z * 2.f - 31};
                    probes.PushBack(Sample(field, center, rays, 14));
                }
        return probes;
    }

    void ProbePage::Bake(Cell cell, std::span<const PackedVertex> corners)
    {
        if (!cell.Wild() || corners.empty()) throw std::invalid_argument("Missing wilderness probe source");
        const auto minY = std::ranges::min(corners, {}, [](const auto& v) { return v.position.y; }).position.y;
        const auto base = int(std::floor(minY)) - 1;
        const auto left = cell.x * Cell::Side, back = cell.z * Cell::Side;
        Field field{left - 4, base - 4, back - 4, Cell::Side + 8, 24};
        Rasterize(field, corners);
        samples[0] = {{float(cell.x), float(base), float(cell.z)}, 1};
        static const auto rays = Rays<16>();
        for (unsigned y = 0; y < Height; ++y)
            for (unsigned z = 0; z < Side; ++z)
                for (unsigned x = 0; x < Side; ++x)
                {
                    const Vec3 center{left + x * 2.f + 1, base + y * 2.f, back + z * 2.f + 1};
                    samples[Index(x,y,z)] = Sample(field, center, rays, 8);
                }
    }
}

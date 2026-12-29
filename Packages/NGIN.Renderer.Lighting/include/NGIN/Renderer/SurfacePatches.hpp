#pragma once

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace NGIN::Renderer
{
    // Geometry-driven placement for bounded scenes. Anchors are attached
    // to real surfaces, including those outside the current view. An object
    // translation moves its ray origins without invalidating the index.
    struct SurfacePatches
    {
        using Point = std::array<float, 3>;
        using Row = std::array<float, 4>;
        static constexpr unsigned Width = 512;
        std::vector<Row> records;
        unsigned count{};

        // Vertex triples in local space, fixed then translated. normal(i)
        // supplies a shading normal for triangle i in that combined stream.
        template <class Normal>
        static auto Build(std::span<const Point> fixed, std::span<const Point> translated,
                          float spacing, Normal normal) -> SurfacePatches
        {
            if (!(spacing > 0) || !std::isfinite(spacing) || fixed.size() % 3 || translated.size() % 3)
                throw std::invalid_argument("Invalid surface patch inputs");
            struct Cell
            {
                std::array<int, 3> index;
                bool moving;
                auto operator==(const Cell&) const -> bool = default;
            };
            // Same spatial hash as SurfaceAtlas.hlsli. Bucket collisions
            // are resolved by comparing actual cell coordinates at lookup.
            struct Hash
            {
                auto operator()(const Cell& cell) const -> std::size_t
                {
                    const auto [x, y, z] = cell.index;
                    std::uint32_t h = x * 73856093u ^ y * 19349663u ^ z * 83492791u ^ (cell.moving ? 1u : 0u);
                    h ^= h >> 16;
                    h *= 0x7feb352du;
                    h ^= h >> 15;
                    h *= 0x846ca68bu;
                    return h ^ (h >> 16);
                }
            };
            struct Anchor
            {
                Point point{}, normal{};
                float error{1};
            };
            // Preserve a second plane along each dominant axis. A prop close
            // to a floor can occupy the same cell without displacing it.
            // Opposite faces of a single plane share their two hemispheres.
            std::unordered_map<Cell, std::array<Anchor, 6>, Hash> cells;
            const auto collect = [&](std::span<const Point> triangles, bool moving) {
                for (std::size_t t = 0; t < triangles.size(); t += 3)
                {
                    auto n = normal((t + (moving ? fixed.size() : 0)) / 3);
                    unsigned axis = 0;
                    for (unsigned j = 1; j < 3; j++)
                        if (std::abs(n[j]) > std::abs(n[axis]))
                            axis = j;
                    if (std::abs(n[axis]) < .001f)
                        continue;
                    const auto& a = triangles[t];
                    const auto& b = triangles[t + 1];
                    const auto& c = triangles[t + 2];
                    float span = 0;
                    for (unsigned j = 0; j < 3; j++)
                        span = std::max(span, std::max({a[j], b[j], c[j]}) - std::min({a[j], b[j], c[j]}));
                    // Large triangles must seed every crossed region. Avoid
                    // stamping all three vertices of a tiny triangle.
                    if (!(span / spacing <= 1024))
                        throw std::invalid_argument("Surface triangle exceeds patch scale");
                    const unsigned steps = std::max(1u, unsigned(std::ceil(2 * span / spacing)));
                    for (unsigned y = 0; y < steps; y++)
                        for (unsigned x = 0; x + y < steps; x++)
                        {
                            const float u = (x + 1.f / 3) / steps, v = (y + 1.f / 3) / steps;
                            Cell cell{{}, moving};
                            Anchor sample{{}, n, 0};
                            for (unsigned j = 0; j < 3; j++)
                            {
                                sample.point[j] = a[j] + u * (b[j] - a[j]) + v * (c[j] - a[j]);
                                const float f = sample.point[j] / spacing;
                                if (!(std::abs(f) < 1e6f))
                                    throw std::invalid_argument("Surface patch out of bounds");
                                cell.index[j] = int(std::floor(f));
                                const float delta = f - cell.index[j] - .5f;
                                sample.error += delta * delta;
                            }
                            auto& slots = cells[cell];
                            auto& first = slots[2 * axis];
                            auto& other = slots[2 * axis + 1];
                            const auto distinct = [&](const Anchor& lhs, const Anchor& rhs) {
                                float d = 0;
                                for (unsigned j = 0; j < 3; j++)
                                    d += (lhs.point[j] - rhs.point[j]) * rhs.normal[j];
                                return std::abs(d) > spacing * .24f;
                            };
                            if (sample.error < first.error)
                            {
                                if (first.error < 1 && distinct(first, sample))
                                    other = first;
                                else if (other.error < 1 && !distinct(other, sample))
                                    other = {};
                                first = sample;
                            }
                            else if (sample.error < other.error && distinct(sample, first))
                                other = sample;
                        }
                }
            };
            collect(fixed, false);
            collect(translated, true);
            if (cells.empty() || cells.size() > 1048576)
                throw std::invalid_argument("Invalid surface cache extent");

            const unsigned buckets = std::bit_ceil(unsigned(cells.size()) * 2);
            const auto bucket = [buckets](const Cell& cell) { return 1 + (Hash{}(cell) & (buckets - 1)); };
            SurfacePatches result;
            auto& data = result.records;
            data.resize(1 + buckets);
            for (const auto& [cell, anchors] : cells)
                for (const auto& anchor : anchors)
                    if (anchor.error < 1)
                        data[bucket(cell)][1]++;
            for (unsigned i = 1; i <= buckets; i++)
            {
                auto& row = data[i];
                row[0] = float(result.count);
                result.count += unsigned(row[1]);
                row[1] = row[0];
            }
            // Header, [start,end) bucket ranges, then pairs of float4
            // packing anchor + motion flag and unit normal per patch.
            data[0] = {spacing, float(buckets - 1), float(buckets + 1), float(result.count)};
            data.resize((buckets + 1 + 2 * result.count + Width - 1) / Width * Width);
            for (const auto& [cell, anchors] : cells)
                for (const auto& a : anchors)
                    if (a.error < 1)
                    {
                        const auto i = buckets + 1 + 2 * unsigned(data[bucket(cell)][1]++);
                        data[i] = {a.point[0], a.point[1], a.point[2], float(cell.moving)};
                        data[i + 1] = {a.normal[0], a.normal[1], a.normal[2], 0};
                    }
            return result;
        }
    };
}

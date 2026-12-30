#pragma once

#include "../src/Architecture.hpp"
#include <limits>

namespace Meadow
{
    // One query per click. Keep the uploaded triangle positions and indices
    // but only the textures needed to reject hits on transparent texels.
    struct RoomPicker
    {
        Geometry geometry;
        ArchitectureRanges ranges;

        void Adopt(Geometry&& models, ArchitectureRanges&& mapping)
        {
            geometry = std::move(models);
            ranges = std::move(mapping);
            for (auto& m : geometry.models)
            {
                m.normal = std::vector<unsigned char>{};
                if (m.id < 300 || m.id >= 400) m.albedo = std::vector<unsigned char>{};
            }
        }

        auto Pick(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                  std::array<double, 3>& hit) const -> std::uint64_t
        {
            using namespace NGIN::Math;
            const Vector3<double> eye{origin[0], origin[1], origin[2]};
            const Vector3<double> ray{direction[0], direction[1], direction[2]};
            const auto point = [](const Vertex& v) { return Vector3<double>{v.x, v.y, v.z}; };
            double nearest = std::numeric_limits<double>::infinity();
            std::uint64_t object{};
            for (const auto& model : geometry.models)
            {
                for (std::size_t i = 0; i < model.indices.size(); i += 3)
                {
                    const auto& a = model.vertices[model.indices[i]];
                    const auto& b = model.vertices[model.indices[i + 1]];
                    const auto& c = model.vertices[model.indices[i + 2]];
                    const auto e1 = point(b) - point(a), e2 = point(c) - point(a);
                    const auto p = Cross(ray, e2);
                    const auto det = Dot(e1, p);
                    if (std::abs(det) < 1.e-10) continue;
                    const auto offset = eye - point(a);
                    const auto u = Dot(offset, p) / det;
                    if (u < 0 || u > 1) continue;
                    const auto q = Cross(offset, e1);
                    const auto v = Dot(ray, q) / det;
                    if (v < 0 || u + v > 1) continue;
                    const auto t = Dot(e2, q) / det;
                    if (t <= 0 || t >= nearest) continue;
                    if (!model.albedo.empty())
                    {
                        const auto pixel = [&](auto field) {
                            const double f = (1 - u - v) * (a.*field) + u * (b.*field) + v * (c.*field);
                            return std::min(511u, unsigned(512 * (f - std::floor(f))));
                        };
                        const auto index = pixel(&Vertex::u) + 512 * pixel(&Vertex::v);
                        if (model.albedo[index * 4 + 3] < 128) continue;
                    }
                    nearest = t;
                    object = 0; // Uneditable shell occludes editable objects behind it.
                    for (const auto& range : ranges)
                        if (range.model == model.id && i >= range.firstIndex && i - range.firstIndex < range.indexCount)
                        {
                            object = range.object;
                            break;
                        }
                }
            }
            if (object)
                for (unsigned j = 0; j < 3; ++j) hit[j] = origin[j] + nearest * direction[j];
            return object;
        }
    };
}

#include "Chapel.hpp"
#include "Architecture.hpp"

#include <NGIN/Math/Vector.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <fstream>
#include <numbers>
#include <optional>
#include <stdexcept>
#include <utility>

namespace Meadow
{
    namespace
    {
        using V = NGIN::Math::Vector3F;
        constexpr V X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
        constexpr V Site{ChapelX, ChapelY, ChapelZ};
        constexpr float Pi = std::numbers::pi_v<float>;
        constexpr V Limestone{.74f, .705f, .67f}, Trim{.98f, .89f, .72f}, Damp{.46f, .55f, .47f};
        constexpr V Oak{.59f, .33f, .15f}, Iron{.054f, .042f, .031f}, Brass{.54f, .27f, .064f};

        // The first four materials are stored as colour and normal pairs in chapel.bin.
        enum Surface : unsigned
        {
            Masonry,
            Ashlar,
            Stone,
            Timber,
            Paint,
            Flame,
            Count
        };

        struct Plane
        {
            V origin, along = X, front = Z;
            auto At(float x, float y, float d = 0) const -> V { return origin + along * x + Y * y + front * d; }
            auto Shift(float x, float y = 0, float d = 0) const -> Plane { return {At(x, y, d), along, front}; }
        };

        auto Unit(V v) -> V
        {
            return v * (1.f / std::sqrt(std::max(1.e-12f, NGIN::Math::Dot(v, v))));
        }

        // A two-centred arch. The two arcs meet at the apex. All
        // openings and their mouldings share these exact points.
        auto ArchPoint(const Plane& p, float radius, float rise, float t) -> V
        {
            const float a = Pi / 3 * (1 - std::abs(t));
            return p.At(std::copysign(radius * (2 * std::cos(a) - 1), t), rise * std::sin(a) / .8660254f);
        }

        struct Workshop
        {
            Geometry geometry;
            unsigned seed = 0x645AB123;
            std::optional<std::span<const ArchitecturePose>> poses;
            ArchitectureRanges* ranges{};

            explicit Workshop(const std::filesystem::path& directory)
            {
                std::ifstream input(directory / "chapel.bin", std::ios::binary);
                std::vector<unsigned char> map(512 * 512 * 3);
                geometry.models.resize(Count);
                for (unsigned i = 0; i < Count; ++i)
                {
                    auto& model = geometry.models[i];
                    model.id = i == Flame ? 400 : 200 + i;
                    model.worldSpace = true;
                    if (i >= Paint)
                        continue;
                    for (auto* rgba : {&model.albedo, &model.normal})
                    {
                        if (!input.read(reinterpret_cast<char*>(map.data()), map.size()))
                            throw std::runtime_error("Missing or incomplete chapel material kit");
                        rgba->reserve(512 * 512 * 4);
                        for (std::size_t j = 0; j < map.size(); j += 3)
                            rgba->insert(rgba->end(), {map[j], map[j + 1], map[j + 2], 255});
                    }
                }
                if (input.peek() != EOF)
                    throw std::runtime_error("Unexpected chapel material data");
            }

            // Generate every source part exactly once, even when deleted or duplicated.
            // This preserves the random sequence for all subsequent details in the ruin.
            using Offsets = std::array<std::pair<std::size_t, std::size_t>, Count>;
            auto BeginPart() const -> Offsets
            {
                Offsets offsets{};
                for (unsigned i = 0; i < Count; ++i)
                    offsets[i] = {geometry.models[i].vertices.size(), geometry.models[i].indices.size()};
                return offsets;
            }

            void EndPart(const Offsets& offsets, unsigned key, std::array<double, 3> pivot)
            {
                if (!poses)
                    return;
                const auto copies = std::ranges::count(*poses, key, &ArchitecturePose::key);
                for (unsigned i = 0; i < Count; ++i)
                {
                    auto& model = geometry.models[i];
                    auto [firstVertex, firstIndex] = offsets[i];
                    const auto indexCount = model.indices.size() - firstIndex;
                    if (!indexCount)
                        continue;
                    if (!copies)
                    {
                        model.vertices.resize(firstVertex);
                        model.indices.resize(firstIndex);
                        continue;
                    }
                    std::vector<Vertex> source;
                    std::vector<unsigned> indices;
                    if (copies > 1)
                    {
                        source.assign(model.vertices.begin() + firstVertex, model.vertices.end());
                        indices.assign(model.indices.begin() + firstIndex, model.indices.end());
                    }
                    for (const auto& pose : *poses)
                    {
                        if (pose.key != key)
                            continue;
                        if (firstIndex != offsets[i].second)
                        {
                            model.vertices.insert(model.vertices.end(), source.begin(), source.end());
                            for (auto index : indices)
                                model.indices.push_back(index + unsigned(firstVertex - offsets[i].first));
                        }
                        pose.Apply(model, firstVertex, firstIndex, pivot);
                        if (ranges)
                            ranges->push_back({model.id, pose.object, firstIndex, indexCount});
                        firstVertex = model.vertices.size();
                        firstIndex = model.indices.size();
                    }
                }
            }

            auto Roll(float lo, float hi) -> float
            {
                seed = seed * 1664525u + 1013904223u;
                return lo + (hi - lo) * (float(seed >> 8) / 16777216);
            }

            void Face(Surface id, V tint, V a, V b, V c, V d)
            {
                const auto n = Unit(NGIN::Math::Cross(b - a, c - a));
                const bool floor = std::abs(n.Y()) > std::max(std::abs(n.X()), std::abs(n.Z()));
                const auto u = !floor && std::abs(n.X()) > std::abs(n.Z()) ? Z : X;
                const auto v = floor ? Z : Y;
                const float scale = id == Masonry ? .28f : id == Stone ? .64f : id == Timber ? .31f : .45f;
                auto& mesh = geometry.models[id];
                const auto k = unsigned(mesh.vertices.size());
                for (const auto& p : {a, b, c, d})
                {
                    const V at = Site + p;
                    const float s = NGIN::Math::Dot(p, u) * scale, t = NGIN::Math::Dot(p, v) * -scale;
                    mesh.vertices.push_back(
                        {at.X(), at.Y(), at.Z(), n.X(), n.Y(), n.Z(), s, t, tint.X(), tint.Y(), tint.Z(), 0});
                }
                mesh.indices.insert(mesh.indices.end(), {k, k + 1, k + 2, k, k + 2, k + 3});
            }

            // Sweep a closed section between two faces. Extents are full dimensions.
            void Slab(Surface id, V colour, V a, V b, V c, V d, V depth)
            {
                if (NGIN::Math::Dot(NGIN::Math::Cross(b - a, c - a), depth) < 0)
                    depth = depth * -1.f;
                const auto s = depth * .5f;
                Face(id, colour, a + s, b + s, c + s, d + s);
                Face(id, colour, d - s, c - s, b - s, a - s);
                Face(id, colour, a - s, b - s, b + s, a + s);
                Face(id, colour, b - s, c - s, c + s, b + s);
                Face(id, colour, c - s, d - s, d + s, c + s);
                Face(id, colour, d - s, a - s, a + s, d + s);
            }

            void Box(const Plane& p, Surface id, V colour, float w, float h, float depth)
            {
                const float x = w * .5f, y = h * .5f;
                Slab(id, colour, p.At(-x, -y), p.At(x, -y), p.At(x, y), p.At(-x, y), p.front * depth);
            }

            void Rod(Surface id, V colour, V a, V b, float width, float height)
            {
                const auto dir = Unit(b - a);
                const auto side = Unit(NGIN::Math::Cross(dir, std::abs(dir.Y()) > .97f ? Z : Y));
                const auto u = side * (.5f * width);
                Slab(id, colour, a - u, a + u, b + u, b - u, NGIN::Math::Cross(side, dir) * height);
            }

            void Ring(const Plane& p, Surface id, V tint, float radius, float band, float depth, int count)
            {
                auto at = [&](int i, float r)
                {
                    const float a = 2 * Pi * i / count;
                    return p.At(r * std::cos(a), r * std::sin(a));
                };
                for (int i = 0; i < count; ++i)
                    Slab(id, tint, at(i, radius), at(i, radius + band), at(i + 1, radius + band), at(i + 1, radius),
                         p.front * depth);
            }

            void Arch(const Plane& p, V tint, float r, float rise, float band, float depth, int segments)
            {
                for (int i = -segments; i < segments; ++i)
                {
                    const float a = float(i) / segments, b = float(i + 1) / segments;
                    Slab(Stone, tint * Roll(.82f, 1.04f), ArchPoint(p, r, rise, a),
                         ArchPoint(p, r + band, rise + band, a), ArchPoint(p, r + band, rise + band, b),
                         ArchPoint(p, r, rise, b), p.front * depth);
                }
            }

            // Copper stars in the centre of the stone roses. The smaller
            // oculi leave real openings in the shadows of the sanctuary.
            void Rose(const Plane& p, float r, int petals)
            {
                Ring(p, Stone, Trim, .93f * r, .10f * r, .18f, 24);
                Ring(p, Stone, Trim, .24f * r, .075f * r, .15f, 12);
                for (int j = 0; j < petals; ++j)
                {
                    const float angle = 2 * Pi * j / petals;
                    const float x = std::cos(angle), y = std::sin(angle);
                    const auto circle = p.Shift(x * .62f * r, y * .62f * r);
                    Ring(circle, Stone, Limestone, .255f * r, .059f * r, .135f, 12);
                    Rod(Paint, Brass, p.At(0, 0), p.At(.26f * x * r, .26f * y * r), .019f, .02f);
                }
            }

            void Tracery(const Plane& p, float r, float sill, float shoulder, float rise, bool east)
            {
                const V trim = east ? Trim : Limestone;
                const float height = shoulder - sill;
                for (const float side : {-1.f, 1.f})
                {
                    Box(p.Shift(side * (r + .08f), sill + height * .5f), Stone, trim, .23f, height, .78f);
                    Box(p.Shift(side * (r + .09f), shoulder), Stone, trim, .34f, .14f, .91f);
                    const auto left = p.Shift(side * .48f * r, shoulder - .16f * r);
                    Arch(left, trim, r * .428f, .68f * r, .077f * r, .19f, 6);
                    Box(p.Shift(.937f * side * r, shoulder - .114f * r), Stone, trim, .164f * r, .174f * r, .217f);
                }
                Box(p.Shift(0, sill + height * .5f), Stone, trim, r * .107f, height, .24f);
                for (int i = 1; i <= 2; ++i)
                    Box(p.Shift(0, sill + height * i / 3), Paint, Iron, 2 * r, .033f, .047f);
                Box(p.Shift(0, sill), Stone, trim, r * 2 + .76f, .19f, 1.04f);
                Arch(p.Shift(0, shoulder), trim, r - .035f, rise - .045f, .21f, .79f, 10);
                Arch(p.Shift(0, shoulder), Trim, r + .112f, rise + .092f, .059f, .93f, 10);
                const auto eye = p.Shift(0, shoulder + .734f * r);
                if (east)
                    Rose(eye, .495f * r, 6);
                else
                    Ring(eye, Stone, trim, .413f * r, .079f * r, .194f, 16);
            }

            // Each bay is cut around its opening, including the reveal and
            // the spandrels above the head. Nothing transparent blocks a GI ray.
            void Wall(const Plane& p, float halfSpan, float radius, float sill, float shoulder, float rise, bool gable,
                      bool entrance)
            {
                const auto top = [&](float x)
                {
                    return gable ? 10.96f - .98f * std::abs(x) : entrance ? 5.16f : 6.32f;
                };
                auto panel = [&](float a, float b, float bottom)
                {
                    Slab(Masonry, Limestone, p.At(a, bottom), p.At(b, bottom), p.At(b, top(b)), p.At(a, top(a)),
                         p.front * .62f);
                };
                panel(-halfSpan, -radius, -.35f);
                panel(radius, halfSpan, -.35f);
                if (!entrance)
                {
                    Box(p.Shift(0, .5f * sill - .15f), Masonry, Limestone, radius * 2, sill + .3f, .62f);
                    Tracery(p, radius, sill, shoulder, rise, gable);
                }
                const auto arc = p.Shift(0, shoulder);
                for (int j = -10; j < 10; ++j)
                {
                    const V a = ArchPoint(arc, radius, rise, j / 10.f);
                    const V b = ArchPoint(arc, radius, rise, (j + 1) / 10.f);
                    const float x0 = NGIN::Math::Dot(a - p.origin, p.along);
                    const float x1 = NGIN::Math::Dot(b - p.origin, p.along);
                    Slab(Masonry, Limestone, a, b, p.At(x1, top(x1)), p.At(x0, top(x0)), p.front * .62f);
                }
            }

            void Facade()
            {
                const Plane end{V{0, 0, 8.35f}};
                Wall(end, 4.77f, 1.27f, 0, 2.45f, 1.89f, false, true);
                for (int j = 0; j < 3; ++j)
                {
                    const float r = 1.26f + .185f * j, rise = 1.89f + .185f * j;
                    const float depth = .79f + .19f * j;
                    Arch(end.Shift(0, 2.45f), j == 1 ? Damp : Trim, r, rise, .186f, depth, 10);
                    for (float sign : {-1.f, 1.f})
                    {
                        Box(end.Shift(sign * (r + .09f), 1.22f), Stone, Trim, .19f, 2.46f, depth);
                        Box(end.Shift(sign * (r + .11f), 2.4f), Stone, Limestone, .25f, .21f, depth + .09f);
                    }
                }
                // Circular rose through both sides of the west gable.
                const auto rose = end.Shift(0, 7.07f);
                constexpr float radius = 1.49f;
                auto top = [&](float x) { return end.At(x, 10.96f - .98f * std::abs(x)); };
                for (float sign : {-1.f, 1.f})
                {
                    const float edge = sign * radius;
                    Slab(Ashlar, Limestone, end.At(edge, 5.16f), end.At(sign * 4.77f, 5.16f), top(sign * 4.77f),
                         top(edge), Z * .62f);
                    for (int i = 0; i < 10; ++i)
                    {
                        const float a = Pi * i / 20, b = Pi * (i + 1) / 20;
                        const float x = edge * std::cos(a), y = edge * std::cos(b);
                        Slab(Ashlar, Limestone, rose.At(x, radius * std::sin(a)), rose.At(y, radius * std::sin(b)),
                             top(y), top(x), Z * .62f);
                        Slab(Ashlar, Limestone, rose.At(x, -radius * std::sin(a)), rose.At(y, -radius * std::sin(b)),
                             end.At(y, 5.16f), end.At(x, 5.16f), Z * .62f);
                    }
                }
                Rose(rose, radius, 6);
                Ring(rose, Stone, Trim, radius - .03f, .19f, .81f, 40);
                Ring(rose, Stone, Limestone, radius + .14f, .12f, .99f, 40);
                Box(end.Shift(0, 5.16f), Stone, Damp, 9.79f, .19f, .87f);
                for (float sign : {-1.f, 1.f})
                {
                    // Blind niches flank the entry. Rain-darkened voussoirs
                    // and a pair of dry corbels shelter the old votive ledges.
                    const auto niche = end.Shift(sign * 3.03f, 1.24f, .32f);
                    Box(niche.Shift(0, .86f), Ashlar, Damp, 1.22f, 1.74f, .094f);
                    Box(niche, Stone, Trim, 1.59f, .22f, .95f);
                    Arch(niche.Shift(0, 1.72f), Limestone, .59f, .85f, .19f, .52f, 7);
                    Arch(niche.Shift(0, 1.72f), Trim, .77f, 1.03f, .08f, .61f, 7);
                    Ring(niche.Shift(0, 1.91f, .063f), Stone, Trim, .219f, .058f, .135f, 16);
                    for (float s : {-1.f, 1.f})
                    {
                        Box(niche.Shift(s * .683f, .86f), Stone, Limestone, .19f, 1.74f, .5f);
                        Box(niche.Shift(s * .683f, 1.71f), Stone, Trim, .31f, .18f, .67f);
                        Box(niche.Shift(s * .484f, -.24f), Stone, Limestone, .23f, .34f, .62f);
                    }
                    Box(end.Shift(sign * 4.42f, 2.71f, .34f), Ashlar, Damp, .65f, 5.46f, .51f);
                    Box(end.Shift(sign * 4.42f, 5.47f, .34f), Stone, Trim, .79f, .22f, .71f);
                }
                for (float z : {-8.35f, 8.35f})
                    for (float sign : {-1.f, 1.f})
                        Rod(Stone, Trim, V{0, 10.96f, z}, V{sign * 4.93f, 6.13f, z}, 1.01f, .26f);

                // A small bellcote sits astride the ridge, shaped by the same
                // two-centred arch as the double doors beneath it.
                const Plane tower = end.Shift(0, 10.88f);
                Box(tower, Ashlar, Limestone, 2.23f, .58f, .91f);
                for (float sign : {-1.f, 1.f})
                {
                    Box(tower.Shift(.48f * sign, -.62f), Ashlar, Limestone, .96f, .71f, .68f);
                    Box(tower.Shift(.74f * sign, .96f), Ashlar, Limestone, .42f, 1.46f, .68f);
                    Box(tower.Shift(.74f * sign, 1.66f), Stone, Trim, .59f, .17f, .84f);
                }
                Arch(tower.Shift(0, 1.73f), Trim, .56f, .74f, .37f, .71f, 7);
                Box(tower.Shift(0, 1.67f), Timber, Oak, 1.27f, .12f, .16f);
                for (int i = 0; i < 6; ++i)
                    Box(tower.Shift(0, 1.52f - i * .1f), Paint, Brass * .47f, .26f + i * i * .014f, .11f,
                        .25f + i * i * .011f);
                Box(tower.Shift(0, .91f), Paint, Iron, .116f, .17f, .116f);
                Box(tower.Shift(0, 3.14f), Paint, Iron, .112f, 1.1f, .112f);
                Box(tower.Shift(0, 3.37f), Paint, Iron, .62f, .107f, .112f);
            }

            void Doors(float opening)
            {
                for (float sign : {-1.f, 1.f})
                {
                    const auto start = BeginPart();
                    const float a = opening * 1.58f;
                    const Plane hinge{V{sign * 1.264f, 0, 8.26f}, V{-sign * std::cos(a), 0, -std::sin(a)},
                                      V{-sign * std::sin(a), 0, std::cos(a)}};
                    const auto arch = hinge.Shift(1.264f, 2.45f);
                    for (int j = 0; j < 10; ++j)
                    {
                        const auto topA = ArchPoint(arch, 1.264f, 1.89f, j * .1f - 1);
                        const auto topB = ArchPoint(arch, 1.264f, 1.89f, (j + 1) * .1f - 1);
                        const auto foot = [](V p) { return V{p.X(), .012f, p.Z()}; };
                        Slab(Timber, Oak * Roll(.82f, 1.14f), foot(topA), foot(topB), topB, topA, hinge.front * .116f);
                    }
                    for (float side : {-1.f, 1.f})
                    {
                        for (float y : {.4f, 1.93f, 2.83f})
                        {
                            Box(hinge.Shift(.56f, y, side * .07f), Paint, Iron, 1.13f, .103f, .04f);
                            for (float x : {.13f, .42f, .75f, 1.06f})
                                Box(hinge.Shift(x, y, side * .091f), Paint, Brass * .42f, .042f, .042f, .028f);
                        }
                        Box(hinge.Shift(1.08f, 1.31f, side * .086f), Paint, Iron, .16f, .26f, .066f);
                        Ring(hinge.Shift(1.08f, 1.19f, side * .13f), Paint, Brass * .68f, .098f, .028f, .038f, 12);
                    }
                    EndPart(start, sign < 0 ? 1 : 2, {sign < 0 ? 261.736 : 264.264, 68.82, 264.26});
                }
            }

            void Column(const Plane& p)
            {
                // Three clustered shafts and successive setbacks to the springing.
                Box(p.Shift(0, 2.85f), Ashlar, Damp, .57f, 5.8f, 1.05f);
                for (float x : {-.22f, 0.f, .22f})
                {
                    const float r = x == 0 ? .127f : .092f;
                    const auto base = p.At(x, .41f, x == 0 ? -.66f : -.53f);
                    for (int k = 0; k < 8; ++k)
                    {
                        auto offset = [&](int i)
                        {
                            const float a = Pi * .25f * i;
                            return base + (X * std::cos(a) + Z * std::sin(a)) * r;
                        };
                        const auto a = offset(k), b = offset(k + 1);
                        Face(Stone, Limestone, a, a + Y * 5.12f, b + Y * 5.12f, b);
                    }
                }
                for (const float y : {.18f, 5.67f})
                {
                    Box(p.Shift(0, y, -.2f), Ashlar, Limestone, .86f, .37f, 1.38f);
                    Box(p.Shift(0, y + .24f, -.2f), Stone, Trim, .96f, .112f, 1.55f);
                    Box(p.Shift(0, y + .065f, -.2f), Stone, Trim, .88f, .061f, 1.41f);
                }
                Box(p.Shift(0, 5.46f, -.2f), Stone, Trim, .72f, .125f, 1.23f);
                // Exterior stepped buttress and sloping weather cap.
                for (int i = 0; i < 3; ++i)
                {
                    const float width = .91f - i * .133f;
                    Box(p.Shift(0, -.67f + i * 2.51f, .57f - .11f * i), Masonry, Limestone, width, 2.51f,
                        1.22f - i * .22f);
                    Rod(Stone, Limestone, p.At(0, .53f + i * 2.51f, 1.26f - .22f * i),
                        p.At(0, 1.07f + i * 2.51f, .48f - .22f * i), width + .12f, .166f);
                }
            }

            void Nave()
            {
                const Plane east{V{0, 0, -8.35f}};
                Wall(east, 4.77f, 2.21f, 1.94f, 5.62f, 3.34f, true, false);
                for (float side : {-1.f, 1.f})
                {
                    const Plane wall{V{side * 4.45f, 0, 0}, Z, X * side};
                    for (int i = -3; i <= 3; i += 2)
                        Wall(wall.Shift(2.025f * i), 2.025f, 1.14f, 1.44f, 4.04f, 1.76f, false, false);
                    for (int i = -2; i <= 2; ++i)
                        Column(wall.Shift(4.05f * i));
                    Box(wall.Shift(0, .24f), Ashlar, Damp, 16.23f, .54f, .79f);
                    Box(wall.Shift(0, .56f), Stone, Limestone, 16.29f, .138f, .861f);
                    Box(wall.Shift(0, 6.23f), Stone, Limestone, 16.41f, .18f, .92f);
                }
            }

            void Vault()
            {
                // Three intact bays and one breached vault. The springers
                // survive on both sides of the break, with split voussoirs
                // along the exposed edge where the roof has fallen in.
                for (int bay = -2; bay < 2; ++bay)
                {
                    const float z0 = 4.05f * bay;
                    const Plane centre{V{0, 5.84f, z0 + 2.025f}};
                    for (int j = -12; j < 12; ++j)
                    {
                        const float a = j / 12.f, b = (j + 1) / 12.f;
                        const float gap = bay == 0 && j >= -2 && j < 10 ? Roll(1.7f, 3.94f) : 0;
                        const auto arc = centre.Shift(0, 0, -.5f * gap);
                        Slab(Ashlar, V{.66f, .62f, .51f} * Roll(.82f, 1.08f), ArchPoint(arc, 4.24f, 4.01f, a),
                             ArchPoint(arc, 4.24f, 4.01f, b), ArchPoint(arc, 4.48f, 4.27f, b),
                             ArchPoint(arc, 4.48f, 4.27f, a), Z * (4.05f - gap));

                        // The long arrises cross at the central keystone.
                        for (float sign : {-1.f, 1.f})
                        {
                            if (gap > 0 && sign > 0)
                                continue;
                            auto point = [&](float t)
                            {
                                auto q = ArchPoint(centre, 4.12f, 3.92f, t);
                                return q + Z * (.49f * q.X() * sign);
                            };
                            Rod(Stone, Limestone, point(a), point(b), .19f, .23f);
                        }
                    }
                    if (bay != 0)
                        Box(centre.Shift(0, 3.84f), Stone, Trim, .5f, .32f, .56f);
                }
                for (int j = -2; j <= 2; ++j)
                {
                    const Plane beam{V{0, 5.84f, j * 4.05f}};
                    Arch(beam, Limestone, 3.78f, 3.52f, .53f, .44f, 12);
                    Arch(beam, Trim, 3.7f, 3.44f, .1f, .23f, 12);
                    Arch(beam, Trim, 4.03f, 3.77f, .11f, .51f, 12);
                }
            }

            void Paving()
            {
                Box({V{0, -1.32f, 0}}, Masonry, Damp, 9.84f, 2.32f, 17.68f);
                Box({V{0, -.19f, 0}}, Ashlar, Limestone, 10.02f, .32f, 17.85f);
                for (int i = 0; i < 6; ++i)
                {
                    const float h = -.145f * i;
                    Box({V{0, h - .56f, 8.99f + i * .368f}}, Ashlar, Limestone, 4.35f + .46f * i, 1.12f, .375f);
                }
                for (int row = -11; row <= 10; ++row)
                    for (int i = -4; i <= 3; ++i)
                    {
                        const float x = 1.05f * (i + .5f), z = .755f * (row + .5f);
                        const float t = Roll(.45f, .76f);
                        const V tint{.96f * t, .97f * t, t};
                        Box({V{x, -.082f + Roll(-.006f, 0), z}}, Stone, tint, 1.043f, .164f, .747f);
                    }
                // Rust-red marble border and dark slate inlay down the nave.
                for (float side : {-1.f, 1.f})
                {
                    const Plane border{V{.877f * side, .003f, 1.93f}};
                    Box(border, Stone, V{.46f, .112f, .071f}, .27f, .009f, 12.22f);
                    for (float sign : {-1.f, 1.f})
                        Box(border.Shift(.151f * sign), Stone, V{.115f, .138f, .153f}, .034f, .011f, 12.22f);
                    for (int i = -15; i <= 15; ++i)
                        if (Roll(0, 1) > .09f)
                        {
                            const auto p = border.Shift(0, .006f, .4f * i);
                            Face(Stone, Trim * Roll(.46f, .84f), p.At(-.095f, 0), p.At(0, 0, .16f), p.At(.095f, 0),
                                 p.At(0, 0, -.16f));
                        }
                }
                for (int i = 0; i < 3; ++i)
                {
                    const float z = -4.08f - .337f * i;
                    const float h = .159f * (i + 1);
                    Box({V{0, .5f * h - .026f, .5f * (z - 8.31f)}}, Ashlar, Limestone, 8.4f, h, z + 8.31f);
                    Box({V{0, h - .028f, z}}, Stone, Trim, 8.45f, .061f, .103f);
                }
            }

            void Lantern(V origin)
            {
                const Plane p{origin};
                Box(p, Flame, V{8.3f, 3.14f, .69f}, .19f, .31f, .19f);
                for (float side : {-1.f, 1.f})
                {
                    Box(p.Shift(0, .17f * side), Paint, Iron, .31f, .047f, .31f);
                    Box(p.Shift(0, .198f * side), Paint, Brass, .259f, .02f, .259f);
                    for (float z : {-1.f, 1.f})
                        Box(p.Shift(side * .108f, 0, z * .108f), Paint, Iron, .021f, .36f, .021f);
                }
                Box(p.Shift(0, .238f), Paint, Iron, .174f, .071f, .174f);
                for (float side : {-1.f, 1.f})
                {
                    Rod(Paint, Brass, p.At(-.11f, -.16f, side * .11f), p.At(.11f, .16f, side * .11f), .015f, .015f);
                    Rod(Paint, Brass, p.At(.11f, -.16f, side * .11f), p.At(-.11f, .16f, side * .11f), .015f, .015f);
                }
                Ring(p.Shift(0, .322f), Paint, Brass, .05f, .013f, .024f, 9);
            }

            void Sanctuary()
            {
                const auto start = BeginPart();
                const Plane altar{V{0, .461f, -6.31f}};
                Box(altar.Shift(0, .098f), Stone, Damp, 2.39f, .2f, 1.06f);
                Box(altar.Shift(0, .526f), Ashlar, Limestone, 2.09f, .69f, .75f);
                Box(altar.Shift(0, .882f), Stone, Trim, 2.47f, .176f, 1.09f);
                Box(altar.Shift(0, .741f), Stone, Damp, 2.24f, .135f, .928f);
                // Remnant of a red altar frontal with a worn gold edging.
                Box(altar.Shift(0, .977f), Stone, V{.41f, .024f, .016f}, .96f, .017f, 1.13f);
                for (int i = -6; i <= 6; ++i)
                {
                    const float length = Roll(.513f, .609f), x = .073f * i;
                    const auto p = altar.Shift(x, .981f, .577f + .013f * std::sin(i * 1.49f));
                    Box(p.Shift(0, -.5f * length), Stone, V{.39f, .022f, .012f} * Roll(.78f, 1), .074f, length, .027f);
                    Box(p.Shift(0, -.436f), Paint, Brass, .074f, .025f, .031f);
                }
                const auto cross = altar.Shift(0, .996f, -.118f);
                Box(cross.Shift(0, .065f), Paint, Brass, .485f, .13f, .319f);
                Box(cross.Shift(0, 1.19f), Timber, Oak * .61f, .155f, 2.31f, .145f);
                Box(cross.Shift(0, 1.715f), Timber, Oak * .62f, 1.31f, .174f, .135f);
                Box(cross.Shift(0, 1.19f, .081f), Paint, Brass, .055f, 2.28f, .019f);
                Box(cross.Shift(0, 1.715f, .082f), Paint, Brass, 1.27f, .055f, .019f);
                Ring(cross.Shift(0, 1.715f), Paint, Brass, .343f, .039f, .081f, 24);
                EndPart(start, 3, {263, 69.281, 249.69});

                for (float side : {-1.f, 1.f})
                {
                    const auto plinth = altar.Shift(1.45f * side, 0, .51f);
                    Box(plinth.Shift(0, .339f), Stone, Limestone, .346f, .674f, .346f);
                    Box(plinth.Shift(0, .705f), Stone, Trim, .46f, .102f, .46f);
                    Lantern(plinth.At(0, .959f));
                    const Plane bracket{V{3.5f * side, 2.18f, 2.1f}};
                    Box(bracket.Shift(.35f * side, -.242f), Paint, Iron, .9f, .064f, .124f);
                    Box(bracket.Shift(.7f * side, -.49f), Paint, Iron, .104f, .64f, .104f);
                    Box(bracket.Shift(.7f * side, -.64f), Paint, Brass, .16f, .067f, .16f);
                    Rod(Paint, Iron, bracket.At(.27f * side, -.29f), bracket.At(.7f * side, -.73f), .047f, .047f);
                    Lantern(bracket.origin);
                }
            }

            void Pews()
            {
                constexpr std::array<double, 6> rows{253.46, 254.8, 256.14, 257.48, 258.82, 260.16};
                unsigned key = 4;
                for (float sign : {-1.f, 1.f})
                    for (int row = 0; row < 6; ++row)
                    {
                        if (sign > 0 && row == 3)
                            continue;
                        const auto start = BeginPart();
                        const float a = (row == 4 && sign > 0) ? -.32f : Roll(-.065f, .065f);
                        const Plane p{V{sign * Roll(2.24f, 2.44f), 0, -2.54f + row * 1.34f + Roll(-.11f, .11f)},
                                      V{std::cos(a), 0, std::sin(a)}, V{-std::sin(a), 0, std::cos(a)}};
                        const auto tint = Oak * Roll(.5f, .88f);
                        Box(p.Shift(0, .42f), Timber, tint, 2.29f, .081f, .454f);
                        Box(p.Shift(0, .214f, .127f), Timber, tint, 2.2f, .123f, .064f);
                        for (float end : {-1.f, 1.f})
                        {
                            Box(p.Shift(end * 1.114f, .292f), Timber, tint, .094f, .613f, .49f);
                            Box(p.Shift(end * 1.114f, .072f), Timber, tint, .14f, .14f, .637f);
                            Box(p.Shift(end * 1.114f, .596f), Timber, Oak, .126f, .068f, .55f);
                            Rod(Timber, tint, p.At(end * 1.114f, .35f, .179f), p.At(end * 1.114f, .889f, .294f), .096f,
                                .105f);
                        }
                        if (row != 2 || sign < 0)
                        {
                            Box(p.Shift(0, .707f, .252f), Timber, tint, 2.32f, .265f, .063f);
                            Box(p.Shift(0, .865f, .295f), Timber, Oak * .81f, 2.35f, .067f, .108f);
                        }
                        EndPart(start, key++, {sign < 0 ? 260.66 : 265.34, 68.82, rows[row]});
                    }
            }

            void Ivy(const Plane& p, float extent)
            {
                const float drift = Roll(-.67f, .67f);
                V last = p.origin;
                for (float dy = .14f; dy < extent; dy += .14f)
                {
                    const float t = dy / extent;
                    const float dx = drift * t + .076f * std::sin(5 * dy);
                    const V at = p.At(dx, -dy, .057f * std::sin(3 * dy) + .088f * t);
                    Rod(Paint, V{.086f, .072f, .023f}, last, at, .014f, .014f);
                    last = at;
                    for (float sign : {-1.f, 1.f})
                    {
                        const V colour = V{.073f, .161f, .032f} * Roll(.38f, 1);
                        const float r = Roll(.078f, .204f) * (1 - .41f * t);
                        const auto along = p.along * (r * sign);
                        const auto forward = p.front * (r * Roll(.11f, .78f));
                        const auto shoulder = at + along * .73f + forward;
                        const auto tip = at + along * 1.53f + forward * 1.82f - Y * (r * Roll(.38f, 1.72f));
                        const auto back = at + along * .2f;
                        Face(Paint, colour, at, back + Y * (.39f * r), shoulder + Y * (.64f * r), tip);
                        Face(Paint, colour * .71f, at, tip, shoulder - Y * (.74f * r), back - Y * (.32f * r));
                    }
                }
            }

            void Ruin()
            {
                for (int i = 0; i < 13; ++i)
                    Ivy({V{4.13f, 6.29f, Roll(.12f, 3.75f)}, Z, X * -1.f}, Roll(.44f, 4.77f));
                for (int i = 0; i < 9; ++i)
                    Ivy({V{Roll(-3.85f, .22f), 5.19f, 8.82f}}, Roll(.3f, 2.96f));
                for (int i = 0; i < 12; ++i)
                    Ivy({V{Roll(-2.31f, -.61f), 1.99f, -7.86f}}, Roll(.23f, 1.43f));
                for (int i = 0; i < 8; ++i)
                {
                    const float x = Roll(-.75f, 2.85f);
                    const auto p = ArchPoint({V{0, 5.84f, 0}}, 3.75f, 3.49f, x * .2f);
                    Ivy({p}, Roll(.5f, 2.46f));
                }

                // Fragments below the breached bay. Keep the centre of the aisle passable.
                for (int i = 0; i < 126; ++i)
                {
                    const float x = Roll(.83f, 3.71f), z = Roll(.54f, 2.47f);
                    const float r = Roll(.043f, .223f) * (x < 1.4f ? .53f : 1);
                    const auto pivot = V{x, .006f, z};
                    const auto peak = pivot + V{Roll(-.37f, .53f), Roll(.46f, 1.37f), .02f} * r;
                    const V tint = Roll(0, 1) < .45f ? Limestone : Damp;
                    const auto right = V{std::cos(z), 0, std::sin(z)} * r;
                    const auto depth = NGIN::Math::Cross(right, Y);
                    Slab(Stone, tint * Roll(.57f, 1), pivot - right, pivot + right, peak + right * .63f,
                         peak - right * .45f, depth * 1.12f);
                }
                Rod(Timber, Oak * .61f, V{1.52f, .081f, .87f}, V{3.86f, .76f, 2.94f}, .144f, .124f);
                Rod(Timber, Oak * .53f, V{1.84f, .14f, 1.02f}, V{1.12f, .077f, 2.44f}, .11f, .12f);
                for (int i = 0; i < 470; ++i)
                {
                    const float x = Roll(-3.73f, 3.86f), z = Roll(-4.f, 7.79f);
                    if (x < 1.1f && x > -3.2f && Roll(0, 1) > .27f)
                        continue;
                    const float d = Roll(0, 2 * Pi), len = Roll(.041f, .121f);
                    const auto dir = (X * std::sin(d) + Z * std::cos(d)) * len;
                    const auto wing = NGIN::Math::Cross(dir, Y) * .33f;
                    const auto at = V{x, .011f, z};
                    Face(Paint, V{.263f, .16f, .045f} * Roll(.26f, 1.16f), at - dir * .46f, at + wing,
                         at + dir * .63f + Y * .013f, at - wing);
                }
            }

            auto Build(float door) -> Geometry
            {
                Paving();
                Nave();
                Vault();
                Facade();
                Doors(door);
                Sanctuary();
                Pews();
                Ruin();
                return std::move(geometry);
            }
        };

        void CheckDoor(float door)
        {
            if (!std::isfinite(door) || door < 0 || door > 1)
                throw std::invalid_argument("Chapel door fraction must be in [0,1]");
        }
    } // namespace

    auto BuildChapel(const std::filesystem::path& directory, float door) -> Geometry
    {
        CheckDoor(door);
        return Workshop{directory}.Build(door);
    }

    auto BuildChapel(const std::filesystem::path& directory, float door, std::span<const ArchitecturePose> poses,
                     ArchitectureRanges* ranges) -> Geometry
    {
        CheckDoor(door);
        for (const auto& pose : poses)
            if (!pose.key || pose.key > 14)
                throw std::invalid_argument("Unknown chapelPart key");
        Workshop chapel{directory};
        chapel.poses = poses;
        chapel.ranges = ranges;
        return chapel.Build(door);
    }
} // namespace Meadow

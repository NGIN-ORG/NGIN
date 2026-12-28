#include "Canopy.hpp"
#include "Basin.hpp"
#include "Tile.hpp"

#include <NGIN/Math/Vector.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <utility>
#include <vector>

namespace Meadow
{
    namespace
    {
        using V = NGIN::Math::Vector3F;
        constexpr V Up{0, 1, 0};
        constexpr float Tau = 2 * std::numbers::pi_v<float>;

        // Each candidate belongs to a world-space 4 m cell. None of the seeds
        // depend on tile boundaries, traversal order or how many twigs we draw.
        auto Mix(std::uint32_t x) -> std::uint32_t
        {
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            return x ^ (x >> 16);
        }

        struct Dice
        {
            std::uint32_t key;

            auto Roll(float lo = 0.f, float hi = 1.f) -> float
            {
                key = key * 1664525u + 1013904223u;
                return lo + (hi - lo) * (float(key >> 8) * (1.f / 16777216.f));
            }
        };

        // 96 x 160 lots, 651 stems plus one in every 24th lot. Shuffle
        // the extra stems over the 64 cells within each 32 m lot.
        auto LoadCount(int i, int j) -> unsigned
        {
            const unsigned x = unsigned(i + 384), z = unsigned(j + 640);
            const unsigned lot = x / 8 + z / 8 * 96;
            const unsigned cell = (x % 8) + (z % 8) * 8;
            return 10u + ((cell * 29 + lot * 31) % 64 < 11u + (lot % 24 == 0));
        }

        struct Site
        {
            float x, y, z;
            unsigned key, count;
        };

        auto Sample(int i, int j, bool stress) -> Site
        {
            const auto key = Mix(unsigned(i) * 0x5bc80b93u ^ unsigned(j) * 0x79a653d1u ^ 0x75fb677eu);
            Dice random{key};
            const float x = 4 * i + random.Roll(.32f, 3.68f), z = 4 * j + random.Roll(.32f, 3.68f);
            if (stress)
                return {x, BasinHeight(x, z), z, key, LoadCount(i, j)};
            float y{};
            const auto occupied = random.Roll() < BasinWoods(x, z, y);
            return {x, y, z, key, unsigned(occupied)};
        }

        auto Unit(V v) -> V
        {
            const float l = v.X() * v.X() + v.Y() * v.Y() + v.Z() * v.Z();
            return l > 1e-10f ? v * (1 / std::sqrt(l)) : Up;
        }

        auto Axis(float turn) -> V
        {
            return V{std::cos(turn), 0, std::sin(turn)};
        }

        auto VertexAt(Model& m, V p, V n, V c, float u, float v, float wind = 0) -> unsigned
        {
            const auto k = unsigned(m.vertices.size());
            m.vertices.push_back({p.X(), p.Y(), p.Z(), n.X(), n.Y(), n.Z(), u, v, c.X(), c.Y(), c.Z(), wind});
            return k;
        }

        void Quad(Model& m, unsigned k)
        {
            m.indices.insert(m.indices.end(), {k, k + 1, k + 3, k, k + 3, k + 2});
        }

        struct Stand
        {
            Model bark, fronds, crown;
            Stand()
            {
                bark.id = 101;
                fronds.id = 102;
                crown.id = 114;
            }

            void Append(Geometry& geometry)
            {
                for (auto* part : {&bark, &fronds, &crown})
                    if (!part->indices.empty())
                    {
                        part->worldSpace = true;
                        geometry.models.push_back(std::move(*part));
                    }
            }
        };

        struct Tree
        {
            V root, tint, bark;
            float height, radius, turn, spread;
            unsigned key;
        };

        auto Sapling(const Site& site, bool stress) -> Tree
        {
            Dice d{Mix(site.key)};
            const auto y = site.y;
            // Long, pale riparian crowns, open grown oaks and slimmer dark
            // columnar trees on high ground. Mix individuals within a stand.
            const float habit = d.Roll() + std::clamp(y * .0028f, 0.f, .38f);
            const bool pale = habit < .28f, narrow = habit > .92f;
            const float age = d.Roll();
            const float h = stress ? d.Roll(6.7f, 9.1f) : (3.4f + 9.8f * std::sqrt(age)) * (narrow ? 1.18f : 1.f);
            const float r = stress ? 3.7f : h * d.Roll(.33f, .49f) * (narrow ? .56f : pale ? .78f : 1);
            const V color = narrow ? V{.63f, .73f, 1.04f} : pale ? V{1.15f, 1.03f, 1.39f} : V{.88f, .92f, .97f};
            return {V{site.x, y - .21f, site.z},
                    color * d.Roll(.70f, 1.16f),
                    pale ? V{1.16f, 1.23f, 1.06f} : V{.68f, .63f, .53f},
                    h,
                    r,
                    d.Roll(0, Tau),
                    narrow ? .7f : 1.f,
                    site.key};
        }

        // Curved terminal boughs use the upper 76 percent of the cooked
        // silhouette. Lighting follows the outward span, including the back
        // of a crown seen in a water reflection.
        void Tuft(Model& m, V at, V dir, float elevation, float radius, float rise, V color, unsigned sides,
                  float rotation)
        {
            const V right{dir.Z(), 0, -dir.X()};
            const V outward = Unit(dir + Up * elevation);
            const V vertical = NGIN::Math::Cross(outward, right);
            const auto k =
                VertexAt(m, at + outward * (.51f * radius), Unit(outward + Up * .44f), color, .5f, .38f, .19f);
            for (unsigned j = 0; j < sides; ++j)
            {
                const float a = rotation + Tau * j / sides;
                const float u = std::cos(a), v = std::sin(a);
                const V span = right * (radius * u) + vertical * (rise * v);
                const V n = Unit(span + outward * (radius * .47f) + Up * (radius * .38f));
                VertexAt(m, at + span, n, color * (.89f + .19f * v), .5f + .497f * u, .38f - .379f * v,
                         .18f + .07f * v);
                m.indices.insert(m.indices.end(), {k, k + j + 1, k + 1 + (j + 1) % sides});
            }
        }

        // Connected bark rings. Keep UVs in metres so bark fissures have
        // matching scale on trunks, exposed roots and smaller forks.
        void Stem(Model& m, V start, V finish, V tangent, V tint, float width, float tip, unsigned sides)
        {
            const auto along = finish - start;
            const float len = std::sqrt(along.X() * along.X() + along.Y() * along.Y() + along.Z() * along.Z());
            const V u = Unit(NGIN::Math::Cross(along, tangent));
            const V v = Unit(NGIN::Math::Cross(u, along));
            for (unsigned i = 0; i <= sides; ++i)
            {
                const float t = float(i) / sides;
                const V n = u * std::cos(Tau * t) + v * std::sin(Tau * t);
                const auto k = VertexAt(m, start + n * width, n, tint * .75f, t, 0);
                VertexAt(m, finish + n * tip, n, tint, t, len * .55f);
                if (i)
                    Quad(m, k - 2);
            }
        }

        // The cooked leaf map is a 2 by 2 atlas of individual oak leaves.
        // Cluster along a short lateral shoot, alternating the leaf pairs.
        void Spray(Model& out, Dice& d, V base, V direction, V tint, unsigned count)
        {
            const auto side = Unit(NGIN::Math::Cross(direction, Up));
            for (unsigned i = 0; i < count; ++i)
            {
                const float t = float(i + 1) / count;
                const V p = base + direction * t;
                const float spread = d.Roll(.29f, .69f) * (i % 2 ? -1.f : 1.f);
                const V reach = Unit(direction + side * spread + Up * d.Roll(-.34f, .19f));
                const V width = Unit(NGIN::Math::Cross(reach, Up) + Up * d.Roll(-.62f, .62f));
                const V n = Unit(NGIN::Math::Cross(width, reach));
                const auto length = d.Roll(.13f, .238f);
                const float u = d.Roll() < .5f ? .003f : .503f;
                const float v = d.Roll() < .5f ? .003f : .503f;
                const auto k = unsigned(out.vertices.size());
                const V c = tint * d.Roll(.56f, 1.f);
                for (int j = 0; j < 4; ++j)
                {
                    const auto a = float(j % 2), b = float(j / 2);
                    const auto edge = (a - .5f) * length * .78f;
                    VertexAt(out, p + reach * (length * b) + width * edge, Unit(n + width * (a - .5f)), c,
                             u + a * .494f, v + b * .494f, .16f * t + .29f * b);
                }
                Quad(out, k);
            }
        }

        void Mature(Stand& meshes, const Tree& tree, bool close)
        {
            const auto& [root, tint, bark, h, r, turn, spread, key] = tree;
            const V lean = Axis(turn) * (h * .046f);
            auto center = [&](float t) { return root + Up * (h * t) + lean * (t * t * 1.6f - .17f * t); };
            const float radius = h * .021f * spread;
            const unsigned sides = close ? 10 : 4;
            constexpr std::array heights{0.f, .04f, .13f, .27f, .46f, .64f, .82f};
            constexpr std::array widths{1.84f, 1.34f, 1.f, .85f, .74f, .51f, .12f};
            auto& wood = meshes.bark;
            unsigned prev{};
            for (unsigned j = 0; j < heights.size(); j += close ? 1 : 3)
            {
                const auto t = heights[j];
                const auto ring = unsigned(wood.vertices.size());
                for (unsigned i = 0; i <= sides; ++i)
                {
                    const float u = float(i) / sides, a = turn + u * Tau + .52f * t;
                    const float ridge = .5f + .5f * std::sin(4 * a + turn);
                    const float relief = .91f + ridge * (.14f + .28f * (1.f - t) * (1.f - t));
                    const V n = Axis(a);
                    VertexAt(wood, center(t) + n * (radius * widths[j] * relief), n,
                             bark * (.58f + .14f * ridge + .46f * std::min(t * 6, 1.f)), u, h * t * .58f);
                    if (i && j)
                    {
                        const unsigned k = ring + i, p = prev + i;
                        wood.indices.insert(wood.indices.end(), {p - 1, p, k, k, k - 1, p - 1});
                    }
                }
                prev = ring;
            }
            if (close)
                for (int j = 0; j < 4; ++j)
                {
                    const V axis = Axis(turn + j * Tau * .25f);
                    V end = root + axis * (radius * 4.9f);
                    end = V{end.X(), BasinHeight(end.X(), end.Z()) - .09f, end.Z()};
                    Stem(wood, root + Up * (radius * 2.7f), end, Up, bark * .65f, radius * .73f, radius * .14f, 4);
                }

            // Generate identical branch placement at both near resolutions.
            // Separate streams keep fine twigs from moving the coarse outline.
            for (unsigned j = 0; j < 8; ++j)
            {
                Dice random{Mix(key + 2309 * j)};
                const bool leader = j >= 6;
                const float a = turn + j * 2.399963f + random.Roll(-.28f, .28f);
                const auto axis = Axis(a);
                const auto side = NGIN::Math::Cross(Up, axis);
                const auto t = leader ? random.Roll(.75f, .84f) : .415f + .042f * j + random.Roll(-.048f, .048f);
                const auto reach = r * (leader ? .17f : random.Roll(.39f, .64f));
                const auto width = r * random.Roll(.52f, .75f);
                const auto position = center(t) + axis * reach;
                const V color = tint * random.Roll(.82f, 1.08f);
                const float pitch = leader ? 2.4f : random.Roll(-.29f, .97f);
                Tuft(meshes.crown, position, axis, pitch, width, h * (leader ? .198f : .234f), color, 6, a);
                const V base = center(t - .18f);
                const V knee = base + axis * (reach * .54f) + Up * (h * .052f);
                if (!close)
                {
                    if (j < 3)
                        Stem(wood, base, position, side, bark, radius * .47f, .025f, 3);
                    continue;
                }
                Stem(wood, base, knee, side, bark, radius * .51f, radius * .31f, 5);
                Stem(wood, knee, position, side, bark, radius * .31f, .027f, 4);
                Tuft(meshes.crown, position + axis * (.17f * width) - Up * (.071f * h), axis, -.83f, width * .85f,
                     h * .14f, color * .69f, 6, a + .48f);
                for (int fork = 0; fork < (j < 3 ? 2 : 1); ++fork)
                {
                    const auto branch =
                        position + side * (width * (fork ? .54f : -.54f)) - Up * (h * random.Roll(.04f, .13f));
                    Stem(wood, knee, branch, side, bark, radius * .19f, .021f, 3);
                    const V twig = axis * .43f + side * (fork ? .24f : -.24f) - Up * .23f;
                    Stem(wood, branch, branch + twig, side, bark, .022f, .005f, 3);
                    Spray(meshes.fronds, random, branch, twig, color, 4);
                }
            }

            // Epicormic shoots let the player see leaves below the crown.
            if (close)
            {
                Dice d{Mix(key + 3721)};
                for (int i = 0; i < 2; ++i)
                {
                    const auto axis = Axis(turn + i * 2.4f);
                    const auto side = NGIN::Math::Cross(Up, axis);
                    const auto p = center(d.Roll(.12f, .29f));
                    const float length = d.Roll(.57f, 1.11f);
                    const auto q = p + axis * length + Up * d.Roll(.08f, .51f);
                    Stem(wood, p, q, side, bark, radius * .21f, .016f, 4);
                    for (int j = 0; j < 3; ++j)
                    {
                        const V twig = axis * .31f + side * (.27f * (j - 1)) + Up * d.Roll(-.19f, .24f);
                        Stem(wood, q, q + twig, side, bark, .017f, .004f, 3);
                        Spray(meshes.fronds, d, q, twig, tint, 7);
                    }
                }
            }
        }

        // Curved crown groups, oblique silhouette pairs and occupied crown
        // voxels all start with the same envelope of source trees.
        struct Envelope
        {
            float left{}, right{}, nearZ{}, farZ{}, bottom{}, top{};
            V tint{};
            unsigned key{}, count{};

            void Insert(const Tree& tree)
            {
                const auto x = tree.root.X(), y = tree.root.Y(), z = tree.root.Z(), r = tree.radius;
                if (count == 0)
                {
                    left = right = x;
                    nearZ = farZ = z;
                    bottom = top = y;
                    key = tree.key;
                }
                left = std::min(left, x - r);
                right = std::max(right, x + r);
                nearZ = std::min(nearZ, z - r);
                farZ = std::max(farZ, z + r);
                bottom = std::min(bottom, y);
                top = std::max(top, y + tree.height);
                tint = tint + tree.tint;
                ++count;
            }
        };

        // One full-height projection retains a trunk in the gaps. A second
        // plane can take the opposite slant, sharing the same ground point.
        void Silhouette(Model& m, V origin, V dir, V slant, V color, float r, float h)
        {
            const unsigned k = unsigned(m.vertices.size());
            for (int j = 0; j < 4; ++j)
            {
                const float u = float(j % 2), v = float(j / 2);
                const V side = dir * (2 * u - 1);
                VertexAt(m, origin + side * r + (slant + Up * h) * v, Unit(side + Up * v), color * (.42f + .63f * v), u,
                         1 - v, .19f * v);
            }
            Quad(m, k);
        }

        void Proxy(Model& m, const Envelope& group, CrownMode mode)
        {
            const V at{(group.left + group.right) * .5f, group.bottom, (group.nearZ + group.farZ) * .5f};
            const auto h = group.top - group.bottom, rx = (group.right - group.left) * .5f,
                       rz = (group.farZ - group.nearZ) * .5f;
            const auto r = (rx + rz) * .5f;
            const auto color = group.tint * (1.f / group.count);
            Dice random{Mix(group.key)};
            const auto turn = random.Roll(0, Tau);
            const auto a = Axis(turn), b = NGIN::Math::Cross(Up, a);
            if (mode == CrownMode::Impostor)
            {
                Silhouette(m, at, a, b * (r * .14f), color, r * 1.14f, h * 1.06f);
                Silhouette(m, at, b, a * (r * -.14f), color, r * 1.14f, h * 1.06f);
                Tuft(m, at + Up * (h * .72f), a, 3.8f, r, r, color, 4, turn);
            }
            else if (mode == CrownMode::Voxel)
            {
                // Three orthogonal cutouts per occupied 3D cell. Use the
                // actual herb layer and treetops for vertical bounds instead
                // of inflating the profile to the voxel grid.
                Silhouette(m, at, V{1, 0, 0}, V{}, color, rx * 1.1f, h);
                Silhouette(m, at, V{0, 0, 1}, V{}, color, rz * 1.1f, h);
                Tuft(m, at + Up * (h * .78f), V{1, 0, 0}, 6, rz, rx, color, 4, .7854f);
            }
            else
            {
                Silhouette(m, at, a, b * (r * .19f), color, r * 1.03f, h * .97f);
                for (int j = 0; j < 3; ++j)
                {
                    const V axis = Axis(turn + j * Tau / 3);
                    const bool upper = j == 2;
                    const V offset =
                        axis * (r * (upper ? .12f : .35f)) + Up * ((upper ? .75f : random.Roll(.53f, .62f)) * h);
                    Tuft(m, at + offset, axis, upper ? 2.1f : random.Roll(.12f, .58f), r * (upper ? .82f : .95f),
                         h * (upper ? .26f : .37f), color, 4, turn + j * .78f);
                }
            }
        }

        void StressGrove(Stand& meshes, const Site& site)
        {
            // The synthetic population is a dense nursery. Unlike the
            // authored forest it deliberately occupies steep and wet lots.
            const auto tree = Sapling(site, true);
            Dice d{site.key};
            for (unsigned j = 0; j < site.count; ++j)
            {
                const auto x = 4.f * std::floor(site.x * .25f) + (j % 3 + d.Roll(.1f, .9f)) * 4.f / 3;
                const auto z = 4.f * std::floor(site.z * .25f) + j / 3 + d.Roll(.09f, .91f);
                const V root{x, BasinHeight(x, z) - .13f, z};
                const auto h = tree.height * (j == 4 ? 1.f : d.Roll(.29f, .92f)), r = h * d.Roll(.19f, .32f);
                Stem(meshes.bark, root, root + Up * (.69f * h), V{1, 0, 0}, tree.bark, h * .016f, .019f, 4);
                const float turn = d.Roll(0, Tau);
                for (int l = 0; l < 5; ++l)
                {
                    const auto axis = Axis(turn + l * 2.399963f);
                    const auto t = .4f + .095f * l;
                    Tuft(meshes.crown, root + axis * (r * .35f) + Up * (h * t), axis, l == 4 ? 1.8f : .33f, r * .93f,
                         h * .225f, tree.tint, 5, turn);
                }
                const auto axis = Axis(turn);
                const auto origin = root + Up * (h * .32f), shoot = axis * (r * .7f) + Up * .25f;
                Stem(meshes.bark, origin, origin + shoot, NGIN::Math::Cross(Up, axis), tree.bark, .031f, .007f, 3);
                Spray(meshes.fronds, d, origin, shoot, tree.tint, 5);
            }
        }
    } // namespace

    auto CountStems(const Tile& tile, bool stress) -> unsigned
    {
        const int x0 = int(tile.x) / 4, z0 = int(tile.z) / 4, width = int(tile.size) / 4;
        unsigned total = 0;
        for (int z = 0; z < width; ++z)
            for (int x = 0; x < width; ++x)
                total += stress ? LoadCount(x0 + x, z0 + z) : Sample(x0 + x, z0 + z, false).count;
        return total;
    }

    auto BuildCanopy(const Tile& tile, Geometry& geometry, CrownMode mode, bool stress, CanopyStats* stats) -> unsigned
    {
        Stand meshes;
        CanopyStats counters;
        unsigned total = 0;
        const int x0 = int(tile.x) / 4, z0 = int(tile.z) / 4, width = int(tile.size) / 4;
        // A 4 m candidate cell at levels 0..2, then one 8/16/32 m stand.
        const int group = std::max(1, width / 32);
        const float voxelHeight = std::max(5.f, group * 3.f);
        struct Layer
        {
            int y;
            Envelope bounds;
        };
        std::vector<Layer> occupied;
        occupied.reserve(6);
        for (int z = 0; z < width; z += group)
            for (int x = 0; x < width; x += group)
            {
                occupied.clear();
                for (int j = 0; j < group; ++j)
                    for (int i = 0; i < group; ++i)
                    {
                        const auto site = Sample(x0 + x + i, z0 + z + j, stress);
                        if (!site.count)
                            continue;
                        total += site.count;
                        if (stress && tile.level == 0)
                        {
                            StressGrove(meshes, site);
                            counters.individual += site.count;
                            continue;
                        }
                        const auto tree = Sapling(site, stress);
                        if (!stress && tile.level < 2)
                        {
                            Mature(meshes, tree, tile.level == 0);
                            ++counters.individual;
                            continue;
                        }
                        const int y = mode == CrownMode::Voxel
                                          ? int(std::floor((tree.root.Y() + tree.height * .65f) / voxelHeight))
                                          : 0;
                        auto it = std::find_if(occupied.begin(), occupied.end(),
                                               [y](const auto& layer) { return layer.y == y; });
                        if (it == occupied.end())
                        {
                            occupied.push_back({y, {}});
                            it = occupied.end() - 1;
                        }
                        it->bounds.Insert(tree);
                    }
                for (const auto& layer : occupied)
                {
                    Proxy(meshes.crown, layer.bounds, mode);
                    ++counters.proxies;
                }
            }
        meshes.Append(geometry);
        if (stats)
            *stats = counters;
        return total;
    }
} // namespace Meadow

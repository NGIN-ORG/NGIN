#include "Basin.hpp"
#include "Geometry.hpp"
#include "Tile.hpp"

#include <NGIN/Math/Vector.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace Meadow
{
    namespace
    {
        using V = NGIN::Math::Vector3F;
        constexpr V Up{0, 1, 0};
        constexpr float Tau = 2 * std::numbers::pi_v<float>;

        auto Normal(V n) -> V
        {
            return n * (1.f / std::sqrt(std::max(1.e-12f, NGIN::Math::Dot(n, n))));
        }

        auto Smooth(float start, float end, float x) -> float
        {
            const float a = std::clamp((x - start) / (end - start), 0.f, 1.f);
            return a * a * (3 - 2 * a);
        }

        auto Seed(int x, int z) -> unsigned
        {
            unsigned h = unsigned(x) * 0x92837111u + unsigned(z) * 0x689baacd + 971827u;
            h ^= h >> 16;
            h *= 0x7feb352du;
            h ^= h >> 15;
            h *= 0x846ca68bu;
            return h ^ (h >> 16);
        }

        struct Dice
        {
            unsigned seed;
            auto Next(float a = 0, float b = 1) -> float
            {
                seed = 1664525u * seed + 1013904223u;
                return a + (b - a) * float(seed >> 8) * (1.f / 16777216.f);
            }
        };

        // Absolute coordinates keep the same folds in every tile, parent and
        // biome. The high ridges have a different grain from the limestone bed.
        auto Noise(float x, float z) -> float
        {
            const int i = int(std::floor(x)), j = int(std::floor(z));
            const float u = Smooth(0, 1, x - i), v = Smooth(0, 1, z - j);
            auto at = [](int a, int b) { return float(Seed(a, b) >> 8) * (2.f / 16777216.f) - 1.f; };
            return std::lerp(std::lerp(at(i, j), at(i + 1, j), u), std::lerp(at(i, j + 1), at(i + 1, j + 1), u), v);
        }

        struct Valley
        {
            float x, river, width, toe, wall, marsh;

            explicit Valley(float x) : x(x)
            {
                const float bend = Smooth(65, 345, std::abs(x));
                river = -35 + 17 * std::sin(.019f * x) + 2.8f * std::sin(.075f * x) +
                        bend * (103 * std::sin(.005f * x) + 28 * std::sin(.016f * x));
                marsh = Smooth(.08f, .75f, Noise(.003f * x, 71)) * bend;
                width = 10.1f + 2.8f * std::sin(x * .057f) + 1.4f * Noise(x * .111f, 6) + marsh * 24;
                toe = 9 + 2.7f * Noise(x * .042f, 14) + .9f * Noise(x * .24f, 6);
                const float outcrop =
                    std::max(1 - Smooth(16, 54, std::abs(x - 3)), Smooth(.03f, .67f, Noise(x * .009f, 41)) * .89f);
                wall = outcrop * (1 - marsh) * (22 + 5 * Noise(x * .042f, 46) + 2.3f * Noise(x * .186f, 120));
            }

            auto Height(float z) const -> float
            {
                const float v = z - river, d = std::abs(v) - width;
                if (d < 0)
                    return std::max(.52f * d, -2.61f + .45f * Noise(x * .28f, z * .26f));
                const float bank = Noise(x * .061f, z * .049f), chip = Noise(x * .17f, z * .21f);
                const float shore = Smooth(0, 9, d);
                const float shoulder = 17 + 3.4f * bank;
                float y = .149f * std::min(d, 64.f);
                if (v > 0)
                    y += shoulder * Smooth(6, 54, d);
                else
                {
                    const float cliff = wall * Smooth(toe - 1.6f, toe + 2.8f, d + .56f * chip);
                    y += std::lerp(cliff, shoulder + 3, Smooth(14, 62, d));
                }
                y += shore * (.32f * chip + 1.04f * bank);
                y *= 1 - .91f * marsh * (1 - Smooth(12, 104, d));
                if (d <= 32)
                    return y;
                const float upland = Smooth(32, 166, d);
                const float far = Smooth(110, 510, d);
                const float erosion = Noise(.016f * x + .0041f * z, .019f * z - .006f * x);
                const float spur = Noise(.0071f * x, .0063f * z + .09f * erosion);
                const float crest = Noise(.0029f * x + .0019f * z + .14f * spur, .0033f * z - .001f * x);
                const float range = .56f + .44f * Noise(.0014f * x, .0012f * z);
                const float mountain = 1 - std::abs(crest);
                y += upland * (22 + 14 * spur + 8 * erosion + 3 * bank);
                y += far * ((36 + 152 * range) * mountain * mountain + 22 * spur + 17);
                return y;
            }
        };

        auto Woods(const Valley& valley, float z, float y) -> float
        {
            const float x = valley.x, v = z - valley.river, d = std::abs(v) - valley.width;
            if (y < .3f || d < 2 || (v < 0 && valley.wall > 3 && std::abs(d - valley.toe) < 4.4f))
                return 0;
            const float edge = Noise(.026f * x, .029f * z) + .43f * Noise(.081f * x, .077f * z);
            const float shelter = Noise(.0091f * x + .0022f * z, .011f * z - .0051f * x);
            float stand = .93f * Smooth(-.37f, .16f, shelter + .56f * edge + .08f);
            // Tree line along the far bank. Leave the pasture and a footpath
            // under the hazel crowns open to the sky at eye height.
            if (v < 0 && d > valley.toe + 3)
                stand = std::max(stand, .84f * (1 - Smooth(15, 100, std::abs(x))) * (1 - Smooth(28, 66, d)));
            if (v > 0 && z < 48)
            {
                const float verge = std::abs(x + .19f * (z - 10));
                const float rim = 1 - Smooth(5, 16, std::abs(z - 10));
                stand = std::max(stand, .92f * rim * (1 - Smooth(14, 21, verge)));
                const float clearing = 9 + 11 * Smooth(10, -11, z) + 1.4f * edge;
                stand *= std::max(Smooth(clearing, clearing + 3, verge), Smooth(25, 48, z));
            }
            const float path = std::abs(z - 88 + .25f * (x + 72) - 1.4f * std::sin((x + 72) * .18f));
            stand *= std::max(Smooth(4, 9, path), Smooth(9, 24, std::abs(x + 72)));
            return stand * Smooth(188, 135, y) * Smooth(2, 5, d);
        }

        auto Put(Model& m, V p, V n, V c, float u = 0, float v = 0, float wind = 0) -> unsigned
        {
            m.vertices.push_back({p.X(), p.Y(), p.Z(), n.X(), n.Y(), n.Z(), u, v, c.X(), c.Y(), c.Z(), wind});
            return unsigned(m.vertices.size() - 1);
        }

        void Quad(Model& m, unsigned a, unsigned b, unsigned c, unsigned d)
        {
            m.indices.insert(m.indices.end(), {a, b, c, a, c, d});
        }

        auto Turf(const Valley& valley, float z, float y, V normal) -> V
        {
            const float x = valley.x;
            const float moss = Noise(x * .13f, z * .09f);
            const float dry = std::clamp(.39f + .55f * Noise(x * .024f, z * .033f) + .23f * moss, 0.f, 1.f);
            const float stone = std::max(Smooth(.89f, .53f, normal.Y()), Smooth(150, 211, y + 20 * moss));
            const float bank = Smooth(.07f, 1.3f, y + .36f * moss);
            const float shade = 1 - .58f * Woods(valley, z, y);
            const float warmth = Smooth(.04f, 1.14f, y + .13f * moss);
            const V sand = V{.187f, .139f, .083f} * (.39f + .61f * warmth);
            const V green = V{.053f, .118f, .019f} + V{.071f, .058f, .005f} * dry;
            const V ground = sand * (1 - bank) + green * (bank * shade);
            const V rock = V{.252f, .236f, .215f} * (.64f + .31f * Smooth(2, 18, y) + .14f * Noise(.19f * x, .45f * y));
            return (ground * (1 - stone) + rock * stone) * (.93f + .21f * moss + .11f * Noise(.64f * x, .58f * z));
        }

        // Fine ground cover sits on the triangulated ground, even near a bank
        // where the analytic height differs from its one-metre approximation.
        struct Plot
        {
            float y[33][33];

            auto GroundAt(float x, float z) const -> float
            {
                const int i = std::clamp(int(x), 0, 31), j = std::clamp(int(z), 0, 31);
                const float u = x - i, v = z - j;
                const float a = y[i][j], b = y[i + 1][j], c = y[i + 1][j + 1], d = y[i][j + 1];
                return u > v ? a + (b - a) * u + (c - b) * v : a + (c - d) * u + (d - a) * v;
            }
        };

        // Triangle strips along the river. Keep the two banks and cliff lip
        // sampled on the wide grids too, where one cell could bridge the stream.
        // Share normals along every tile edge, regardless of spacing.
        void Ground(const Tile& tile, Model& soil, Model& water, Plot& plot)
        {
            constexpr int cells = 32;
            const float step = tile.size / cells;
            const float drop = step * 1.6f + 6;
            struct Sample
            {
                float z;
                unsigned land, water;
            };
            std::array<Sample, 48> prev{}, column{};
            unsigned last = 0;
            soil.vertices.reserve(1600);
            soil.indices.reserve(8800);
            auto skirt = [&](unsigned a, unsigned b) {
                auto p = soil.vertices[a], q = soil.vertices[b];
                p.y -= drop;
                q.y -= drop;
                const auto k = unsigned(soil.vertices.size());
                soil.vertices.push_back(p);
                soil.vertices.push_back(q);
                Quad(soil, a, b, k + 1, k);
            };
            for (int i = 0; i <= cells; ++i)
            {
                const float x = tile.x + i * step;
                const Valley channel(x), west(x - .65f), east(x + .65f);
                std::array<float, 48> zs{};
                unsigned n = 0;
                for (int j = 0; j <= cells; ++j)
                    zs[n++] = tile.z + j * step;
                if (step >= 2)
                {
                    const float cliff = channel.river - channel.width - channel.toe;
                    for (const auto z :
                         {channel.river, channel.river - channel.width + .61f, channel.river - channel.width - .76f,
                          channel.river + channel.width - .61f, channel.river + channel.width + .76f, cliff - 3,
                          cliff + 2, channel.river + channel.width + 34})
                        if (z > tile.z + .1f && z < tile.z + tile.size - .1f)
                            zs[n++] = z;
                    std::sort(zs.begin(), zs.begin() + n);
                }
                unsigned count = 0;
                for (unsigned j = 0; j < n; ++j)
                {
                    const float z = zs[j];
                    if (count && z - column[count - 1].z < .05f)
                        continue;
                    const float y = channel.Height(z);
                    if (!tile.level)
                        plot.y[i][j] = y;
                    const V normal = Normal(
                        V{west.Height(z) - east.Height(z), 1.3f, channel.Height(z - .65f) - channel.Height(z + .65f)});
                    column[count++] = {z, Put(soil, V{x, y, z}, normal, Turf(channel, z, y, normal)), ~0u};
                }
                if (i == 0 || i == cells)
                    for (unsigned j = 1; j < count; ++j)
                        skirt(column[j - 1].land, column[j].land);
                if (i)
                {
                    auto wet = [&](Sample& s) {
                        if (s.water == ~0u)
                        {
                            const auto& p = soil.vertices[s.land];
                            const Valley ch(p.x);
                            const float t = (p.z - ch.river) / ch.width;
                            const float foam =
                                Smooth(.65f, .99f, std::abs(t)) * (.62f + .34f * Noise(.7f * p.x, .5f * p.z));
                            s.water =
                                Put(water, V{p.x, 0, p.z}, Up, V{std::max(0.f, -p.y), foam, 10 / ch.width}, t, p.x);
                        }
                        return s.water;
                    };
                    auto tri = [&](Sample& a, Sample& b, Sample& c) {
                        soil.indices.insert(soil.indices.end(), {a.land, b.land, c.land});
                        if (std::min({soil.vertices[a.land].y, soil.vertices[b.land].y, soil.vertices[c.land].y}) <=
                            .3f)
                            water.indices.insert(water.indices.end(), {wet(a), wet(b), wet(c)});
                    };
                    skirt(prev[0].land, column[0].land);
                    skirt(prev[last - 1].land, column[count - 1].land);
                    unsigned a = 0, b = 0;
                    while (a + 1 < last || b + 1 < count)
                    {
                        if (b + 1 == count || (a + 1 < last && prev[a + 1].z < column[b + 1].z))
                        {
                            tri(prev[a], column[b], prev[a + 1]);
                            ++a;
                        }
                        else
                        {
                            tri(prev[a], column[b], column[b + 1]);
                            ++b;
                        }
                    }
                }
                std::swap(prev, column);
                last = count;
            }
        }

        // Uneven bevels and a broken edge catch slivers of light across the
        // beds. Anchor each stone by its centre, allowing spill across seams.
        void Stone(Model& rock, Dice& rng, V at, V size, float tilt, float light)
        {
            constexpr int sides = 7;
            const float twist = rng.Next(0, Tau), rake = rng.Next(-.19f, .17f);
            const V tone = V{.241f, .227f, .203f} * light;
            const auto k = Put(rock, at + Up * size.Y(), Up, tone);
            Put(rock, at - Up * size.Y(), Up * (-1.f), tone * .33f);
            for (int j = 0; j < sides; ++j)
            {
                const float a = twist + Tau * j / sides;
                const float x = std::cos(a), z = std::sin(a), span = rng.Next(.77f, 1.14f);
                const V side = Normal(V{x * size.Z(), .09f, z * size.X()});
                const V rim =
                    V{x * size.X(), size.Y() * (x * rake + .07f * z), z * size.Z() + x * size.X() * tilt} * span;
                const float value = rng.Next(.69f, 1.06f);
                Put(rock, at + rim * rng.Next(.68f, 1.12f) - Up * (size.Y() * rng.Next(.74f, 1.13f)), side,
                    tone * (.47f * value));
                Put(rock, at + rim + Up * (size.Y() * rng.Next(.19f, .81f)), side, tone * value);
                Put(rock, at + rim * rng.Next(.48f, .89f) + Up * (size.Y() * rng.Next(.77f, .99f)),
                    Normal(Up + side * .44f), tone * (value * 1.08f));
            }
            for (int j = 0; j < sides; ++j)
            {
                const unsigned a = k + 2 + 3 * j, b = k + 2 + 3 * ((j + 1) % sides);
                Quad(rock, a, a + 1, b + 1, b);
                Quad(rock, a + 1, a + 2, b + 2, b + 1);
                rock.indices.insert(rock.indices.end(), {k, a + 2, b + 2, k + 1, b, a});
            }
        }

        void Scree(const Tile& tile, Model& rock)
        {
            if (tile.level > 2)
                return;
            // Each column belongs to the same world location at each level.
            // Smaller loose rocks stay close to the camera.
            for (int i = 0; i < int(tile.size); i += 2)
            {
                Dice rng{Seed(int(tile.x) + i, 3141)};
                const float x = tile.x + i + rng.Next(.58f, 1.42f);
                const Valley channel(x);
                const float z = channel.river - channel.width - channel.toe;
                if (z < tile.z || z >= tile.z + tile.size || channel.wall < 5)
                    continue;
                const float high = channel.Height(z - 3);
                const float reach = rng.Next(.72f, 2.4f);
                const float tilt = (Valley(x + 1).river - Valley(x - 1).river) * .5f;
                for (float y = channel.Height(z + 3); y < high;)
                {
                    const float h = std::min(high - y, rng.Next(1.48f, 5.2f));
                    if (h < .2f)
                        break;
                    const float ledge = reach + (high - y) * .074f + rng.Next(-.57f, .57f);
                    Stone(rock, rng, V{x, y + .46f * h, z + ledge}, V{rng.Next(1.39f, 2.22f), h * .63f, 2.8f}, tilt,
                          rng.Next(.64f, 1.19f) * (.52f + .48f * Smooth(1, 11, y)));
                    y += h;
                }
            }
            if (tile.level > 1)
                return;
            for (int i = 0; i < int(tile.size); ++i)
            {
                const Valley section(tile.x + i + .5f);
                const float bank = section.width + 8;
                if (tile.z > section.river + bank || tile.z + tile.size < section.river - bank)
                    continue;
                for (int j = 0; j < int(tile.size); ++j)
                {
                    Dice rng{Seed(int(tile.x) + i, int(tile.z) + j)};
                    const float x = tile.x + i + rng.Next(), z = tile.z + j + rng.Next();
                    const float shore = std::abs(z - section.river) - section.width;
                    if (shore > 7 || shore < -3 || rng.Next() > (shore > 2 ? .24f : .61f))
                        continue;
                    const float r = .052f + 1.06f * std::pow(rng.Next(), 4.f);
                    if (tile.level && r < .34f)
                        continue;
                    const float height = Valley(x).Height(z);
                    if (height < -r)
                        continue;
                    Stone(rock, rng, V{x, height - .22f * r, z}, V{r, r * rng.Next(.55f, 1.03f), r * .84f}, .12f,
                          rng.Next(.49f, 1.07f));
                    if (!tile.level && shore > -.1f && shore < 2)
                        for (int k = 0; k < 3; ++k)
                        {
                            const float a = x + .22f * k, b = z + rng.Next(-.3f, .3f), size = rng.Next(.04f, .16f);
                            Stone(rock, rng, V{a, Valley(a).Height(b), b}, V{size, size * .58f, size * .71f}, 0, .73f);
                        }
                }
            }
        }

        auto Plant(Model& m, V root, V p, V n, V c, float w) -> unsigned
        {
            return Put(m, root + p, n, c, p.Y(), 0, w);
        }

        void Blossom(Model& flowers, Dice& rng, V root, float h)
        {
            const float angle = rng.Next(0, Tau);
            const V axis{std::sin(angle), 0, std::cos(angle)};
            const V green{.096f, .15f, .018f};
            const V top = Up * h + axis * rng.Next(-.14f, .14f);
            const unsigned k = Plant(flowers, root, axis * .005f, Up, green, 0);
            Plant(flowers, root, axis * (-.005f), Up, green, 0);
            Plant(flowers, root, top - axis * .003f, Up, green, h);
            Plant(flowers, root, top + axis * .003f, Up, green, h);
            Quad(flowers, k, k + 1, k + 2, k + 3);
            const V light = Normal(Up + axis * .54f);
            const V side{axis.Z(), 0, -axis.X()};
            const V tone = rng.Next() < .29f ? V{.88f, .84f, .71f} : V{.91f, .52f, .028f};
            const float radius = rng.Next(.031f, .058f);
            const unsigned centre = Plant(flowers, root, top, light, V{.49f, .193f, .012f}, h);
            for (unsigned j = 0; j < 7; ++j)
            {
                const float a = Tau * j / 7;
                const V stem = (axis - Up * .54f) * std::cos(a) + side * std::sin(a);
                const V across = side * std::cos(a) - (axis - Up * .54f) * std::sin(a);
                const V tip = top + stem * radius + light * rng.Next(.003f, .023f);
                const unsigned p = Plant(flowers, root, tip - across * (radius * .39f), light, tone, h);
                Plant(flowers, root, tip + across * (radius * .39f), light, tone * .85f, h);
                flowers.indices.insert(flowers.indices.end(), {centre, p, p + 1});
            }
        }

        void Rosette(Model& flowers, Dice& rng, V root, float angle)
        {
            const float size = rng.Next(.11f, .38f);
            for (int j = 0; j < 6; ++j)
            {
                const float a = angle + j * 2.39996f;
                const V d{std::sin(a), 0, std::cos(a)}, s{d.Z(), 0, -d.X()};
                const V n = Normal(Up - d * .31f);
                const V tone = V{.043f, .15f, .024f} * rng.Next(.53f, 1.21f);
                const float span = size * rng.Next(.82f, 1.2f);
                const V centre = d * (span * .65f) + Up * (size * .88f);
                const auto k = Plant(flowers, root, V{0, 0, 0}, n, tone * .34f, 0);
                Plant(flowers, root, centre - s * (span * .18f), Normal(n - s * .34f), tone * .9f, size * .46f);
                Plant(flowers, root, centre + Up * .02f, n, tone * 1.14f, size * .46f);
                Plant(flowers, root, centre + s * (span * .18f), Normal(n + s * .34f), tone * .78f, size * .46f);
                Plant(flowers, root, d * span + Up * (size * .61f), Normal(n + d * .49f), tone, size * .71f);
                flowers.indices.insert(flowers.indices.end(),
                                       {k, k + 1, k + 2, k, k + 2, k + 3, k + 1, k + 4, k + 2, k + 2, k + 4, k + 3});
            }
        }

        void Cover(const Tile& tile, const Plot& plot, Model& grass, Model& flowers)
        {
            constexpr int cells = 82;
            grass.vertices.reserve(4 * cells * cells);
            grass.indices.reserve(6 * cells * cells);
            flowers.vertices.reserve(5600);
            flowers.indices.reserve(9100);
            Dice rng{Seed(int(tile.x), int(tile.z))};
            for (int i = 0; i < cells; ++i)
                for (int j = 0; j < cells; ++j)
                {
                    const float u = (i + rng.Next()) * (32.f / cells), v = (j + rng.Next()) * (32.f / cells);
                    const float y = plot.GroundAt(u, v);
                    if (y < -.03f || std::abs(y - plot.GroundAt(u, v + .56f)) > .48f)
                        continue;
                    const float x = u + tile.x, z = v + tile.z;
                    const float patch = Noise(x * .53f, z * .57f), soil = Noise(.142f * x, .136f * z);
                    const float reeds = 1 - Smooth(.29f, .95f, y);
                    const float vigor = std::clamp(.65f + .27f * patch + .23f * soil, 0.f, 1.f);
                    if (rng.Next() > vigor + .28f)
                        continue;
                    const float angle = rng.Next(0, Tau);
                    const float h = rng.Next(.24f, .61f) * (.54f + .71f * vigor + .58f * reeds);
                    const float span = rng.Next(.24f, .435f);
                    const float dx = std::sin(angle) * span, dz = std::cos(angle) * span;
                    const V side{dx, 0, dz}, normal = Normal(V{-dz, .4f, dx});
                    const V tone = (V{.053f, .121f, .013f} + V{.053f, .077f, .011f} * vigor) * rng.Next(.61f, 1.19f);
                    const V tip = Up * h + V{-dz, 0, dx} * rng.Next(-.39f, .39f);
                    const V left{x - dx, plot.GroundAt(u - dx, v - dz) - .055f, z - dz};
                    const V right{x + dx, plot.GroundAt(u + dx, v + dz) - .055f, z + dz};
                    const float off = rng.Next() < .5f ? 0.f : .5f;
                    const unsigned k = Put(grass, left, normal, tone * .59f, off + .003f, .002f, 0);
                    Put(grass, right, normal, tone * .69f, off + .497f, .002f, 0);
                    Put(grass, right + tip, Normal(normal + side), tone * 1.18f, off + .497f, .998f, h);
                    Put(grass, left + tip, Normal(normal - side), tone * 1.16f, off + .003f, .998f, h);
                    Quad(grass, k, k + 1, k + 2, k + 3);
                    const V root{x, y - .017f, z};
                    if (patch > .13f && y > .72f && rng.Next() < .108f)
                        Blossom(flowers, rng, root, h + .134f);
                    else if (soil < -.16f && rng.Next() < .084f)
                        Rosette(flowers, rng, root, angle);
                }
        }

    } // namespace

    auto BasinHeight(float x, float z) -> float
    {
        return Valley(x).Height(z);
    }

    auto BasinWoods(float x, float z) -> float
    {
        float height;
        return BasinWoods(x, z, height);
    }

    auto BasinWoods(float x, float z, float& height) -> float
    {
        const Valley channel(x);
        height = channel.Height(z);
        return Woods(channel, z, height);
    }

    // Two 256-wide cutouts. Rasterise tapered blades in the same texture
    // consumed by the eye and the shadow views. Keep colour outside the
    // silhouette for filtering, with a transparent gutter at the tips.
    void GrassMap(Model& model)
    {
        model.albedo.assign(512 * 512 * 4, 220);
        for (unsigned i = 3; i < model.albedo.size(); i += 4)
            model.albedo[i] = 0;
        Dice rng{821684};
        for (int variant = 0; variant < 2; ++variant)
            for (int i = 0; i < 34; ++i)
            {
                const float root = rng.Next(21, 235);
                const float bend = rng.Next(-54, 53) + (root - 128) * .18f;
                const float arch = rng.Next(-14, 21);
                const float h = rng.Next(194, 506) * (1 - .18f * std::abs(root - 128) / 128.f);
                const float width = rng.Next(1.37f, 4.36f);
                const float value = rng.Next(163, 247);
                for (int y = 1; y < h; ++y)
                {
                    const float t = y / h;
                    const float x = root + bend * t * t + arch * t * (1 - t) * 4;
                    const float r = width * std::sqrt(1 - t);
                    for (int j = std::max(3, int(x - r)); j <= std::min(252, int(x + r)); ++j)
                    {
                        const float q = std::abs(j + .5f - x);
                        auto p = model.albedo.data() + 4 * (y * 512 + variant * 256 + j);
                        const float c = value * (.94f + .055f * t) + 8 * (1 - Smooth(0, .63f, q));
                        const float alpha = 255 * std::clamp(r + .5f - q, 0.f, 1.f);
                        if (alpha < p[3])
                            continue;
                        p[0] = static_cast<unsigned char>(c * (variant ? .94f : 1.f));
                        p[1] = static_cast<unsigned char>(c);
                        p[2] = static_cast<unsigned char>(c * .86f);
                        p[3] = static_cast<unsigned char>(alpha);
                    }
                }
            }
    }

    void BuildBasin(const Tile& tile, Geometry& geometry)
    {
        // Do not share PRNG state between jobs. A tile rebuilt after eviction
        // must agree with the original regardless of its neighbours' order.
        geometry.models.reserve(geometry.models.size() + 5);
        auto layer = [&](unsigned id) -> Model& {
            auto& m = geometry.models.emplace_back();
            m.id = id;
            m.worldSpace = true;
            return m;
        };
        auto& soil = layer(115);
        auto& water = layer(117);
        Plot plot;
        Ground(tile, soil, water, plot);
        if (water.indices.empty())
            geometry.models.pop_back();
        auto& rock = layer(116);
        Scree(tile, rock);
        if (rock.indices.empty())
            geometry.models.pop_back();
        if (tile.level == 0)
        {
            auto& grass = layer(106);
            auto& flowers = layer(107);
            Cover(tile, plot, grass, flowers);
            if (flowers.indices.empty())
                geometry.models.pop_back();
            if (grass.indices.empty())
                geometry.models.pop_back();
        }
    }

    auto BasinCamera(std::string_view shot, float progress, bool large) -> NGIN::Scene::CameraKey
    {
        using Key = NGIN::Scene::CameraKey;
        const Key lookout{0, 0, BasinHeight(0, 16) + 1.62f, 16, .028f, -.135f, 1.08f};
        if (shot == "lookout")
            return lookout;
        if (shot == "bank")
            return {0, -2, 1.56f, -29, 1.46f, .113f, 1.09f};
        const Key trail{0, -72, BasinHeight(-72, 88) + 1.62f, 88, 1.31f, -.11f, 1.09f};
        if (shot == "trail")
            return trail;
        if (shot == "alpine")
            return {0, 95, 118, -118, -2.55f, -.38f, 1.04f};

        // Unwrap yaw to keep the direction of both banks and the return turn.
        // Look back into the valley at the edges of the traverse.
        struct Point
        {
            float seconds, x, y, z, yaw, pitch;
        };
        const std::array keys{Point{0, 0, lookout.y, 16, .028f, -.135f},
                              Point{4, -2, lookout.y + 1.4f, 12, .21f, -.19f},
                              Point{9, -9, 36, -8, 1.10f, -.39f},
                              Point{15, 39, 57, -53, 1.92f, -.41f},
                              Point{20, 127, 82, -23, 1.66f, -.39f},
                              large ? Point{27, 429, 137, 80, 2.38f, -.51f} : Point{27, 248, 112, 29, 2.53f, -.43f},
                              large ? Point{34, 812, 327, 552, 3.54f, -.53f} : Point{34, 311, 175, 179, 3.86f, -.68f},
                              large ? Point{41, 285, 361, 1110, 4.81f, -.56f} : Point{41, 96, 226, 324, 5.25f, -.69f},
                              large ? Point{49, -666, 337, 735, 5.96f, -.49f} : Point{49, -191, 153, 222, 6.17f, -.62f},
                              large ? Point{56, -791, 238, 93, 6.94f, -.51f} : Point{56, -306, 106, -14, 6.92f, -.42f},
                              large ? Point{62, -514, 215, -484, 8.48f, -.48f}
                                    : Point{62, -169, 166, -248, 8.46f, -.59f},
                              large ? Point{68, -196, 179, -286, 9.96f, -.53f} : Point{68, 49, 147, -188, 9.62f, -.58f},
                              Point{74, -75, 89, -54, 9.12f, -.57f},
                              Point{80, -119, 79, 67, 7.77f, -.51f},
                              Point{85, -78, trail.y + 17, 88, 7.73f, -.60f},
                              Point{89, -73, trail.y + 1.45f, 88, 7.60f, -.14f},
                              Point{90, -72, trail.y, 88, trail.yaw + Tau, trail.pitch}};
        const float seconds = 90 * std::clamp(progress, 0.f, 1.f);
        std::size_t i = 0;
        while (i + 2 < keys.size() && keys[i + 1].seconds < seconds)
            ++i;
        const auto& a = keys[i];
        const auto& b = keys[i + 1];
        const auto& before = keys[i ? i - 1 : 0];
        const auto& after = keys[std::min(i + 2, keys.size() - 1)];
        const float duration = b.seconds - a.seconds, t = (seconds - a.seconds) / duration;
        auto curve = [&](float Point::* p) {
            const float m0 = i == 0 ? 0.f : (b.*p - before.*p) / (b.seconds - before.seconds);
            const float m1 = i + 2 == keys.size() ? 0.f : (after.*p - a.*p) / (after.seconds - a.seconds);
            return std::lerp(a.*p, b.*p, t * t * (3 - 2 * t)) + duration * t * (1 - t) * ((1 - t) * m0 - t * m1);
        };
        const float x = curve(&Point::x), z = curve(&Point::z);
        const float clearance = 1.62f + 17 * Smooth(5, 12, seconds) * Smooth(85, 81, seconds);
        const float y = std::max(curve(&Point::y), std::max(0.f, BasinHeight(x, z)) + clearance);
        return {0, x, y, z, curve(&Point::yaw), curve(&Point::pitch), lookout.fov};
    }
} // namespace Meadow

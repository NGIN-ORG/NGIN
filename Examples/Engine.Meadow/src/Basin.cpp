#include "Basin.hpp"
#include "WorldPage.hpp"
#include "Chapel.hpp"
#include "Geometry.hpp"
#include <NGIN/Renderer/Terrain/Tile.hpp>

#include <NGIN/Math/Vector.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>
#include <stdexcept>

namespace Meadow
{
    using namespace NGIN::Renderer::Terrain;
    namespace
    {
        using V = NGIN::Math::Vector3F;
        using NGIN::Scene::Biome;
        using NGIN::Scene::Landscape;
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

        auto Edit(const Landscape* edits, float x, float z) -> NGIN::Scene::Surface
        {
            return edits ? edits->Sample(x, z) : NGIN::Scene::Surface{};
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
                const float gully = 1 - .49f * Smooth(.16f, .66f, Noise(x * .065f, 19));
                wall = outcrop * (1 - marsh) * gully * (21 + 6 * Noise(x * .042f, 46) + 2.3f * Noise(x * .186f, 120));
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

            auto Height(float z, const Landscape* edits) const -> float
            {
                return Height(z) + Edit(edits, x, z).raise;
            }
        };

        auto Path(float x, float z) -> float
        {
            return std::abs(z - 88 + .25f * (x + 72) - 1.4f * std::sin((x + 72) * .18f));
        }

        auto Footfall(float x, float z) -> float
        {
            if (std::abs(x + 72) > 34 || std::abs(z - 88) > 14)
                return 0;
            return (1 - Smooth(16, 34, std::abs(x + 72))) *
                   (1 - Smooth(.47f, 1.43f, Path(x, z) + Noise(x * 1.6f, z * .87f) * .21f));
        }

        auto Woods(const Valley& valley, float z, float y, NGIN::Scene::Surface edit = {}) -> float
        {
            const float x = valley.x, v = z - valley.river, d = std::abs(v) - valley.width;
            if (edit.exclude || y < .3f || d < 2 || (v < 0 && valley.wall > 3 && std::abs(d - valley.toe) < 4.4f))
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
            const float path = Path(x, z);
            stand *= std::max(Smooth(4, 9, path), Smooth(9, 24, std::abs(x + 72)));
            if (edit.biome != Biome::Natural)
                stand = std::lerp(stand, edit.biome == Biome::Meadow ? 0.f : .93f, edit.biomeWeight);
            return std::min(1.f, stand * Smooth(188, 135, y) * Smooth(2, 5, d) * edit.cover);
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

        struct Habitat
        {
            float path, soil, density, shade, moss;
        };

        auto Surface(const Valley& valley, float z, float y, float up, NGIN::Scene::Surface edit = {}) -> Habitat
        {
            const float x = valley.x;
            const float path = Footfall(x, z), shade = Woods(valley, z, y, edit);
            const float moss = Noise(x * .13f, z * .09f);
            const float fall = Noise(x * .52f, z * .46f);
            const float bank = 1 - Smooth(.07f, 1.3f, y + .36f * moss);
            const float humus = Smooth(.16f, .94f, shade) * Smooth(-1.06f, .47f, .53f * fall - moss + .1f);
            const float soil = std::max(bank, humus);
            const float altitude = Smooth(193, 124, y + 9 * moss) * Smooth(0, .13f, y);
            const float slope = Smooth(.44f, .77f, up + .08f * fall);
            const float vitality = std::clamp(.94f + .27f * moss + .16f * fall, .3f, 1.f);
            const float density = (1 - path) * (1 - .73f * humus) * altitude * slope * vitality;
            return {path, soil, edit.exclude ? 0.f : std::min(1.f, density * edit.cover), shade, moss};
        }

        auto Turf(const Valley& valley, float z, float y, V normal, const Habitat& mix) -> V
        {
            const float x = valley.x;
            const float moss = mix.moss;
            const float dry = std::clamp(.39f + .55f * Noise(x * .024f, z * .033f) + .23f * moss, 0.f, 1.f);
            const float stone = std::max(Smooth(.72f, .32f, normal.Y()), Smooth(150, 211, y + 20 * moss));
            const float bank = Smooth(.07f, 1.3f, y + .36f * moss);
            const float shade = 1 - .44f * mix.shade;
            const float warmth = Smooth(.04f, 1.14f, y + .13f * moss);
            const V sand = V{.187f, .139f, .083f} * (.39f + .61f * warmth);
            const V green = V{.034f, .076f, .012f} + V{.047f, .037f, .005f} * dry;
            const V loam = V{.078f, .05f, .023f} * (.86f + .35f * dry);
            const V ground = sand * (1 - bank) + (green * (1 - mix.soil) + loam * mix.soil) * (bank * shade);
            const V rock = V{.135f, .129f, .12f} * (.64f + .31f * Smooth(2, 18, y) + .14f * Noise(.19f * x, .45f * y));
            const float path = mix.path;
            return ((ground * (1 - stone) + rock * stone) * (1 - path) + V{.112f, .070f, .031f} * path) *
                   (.89f + .26f * moss + .21f * Noise(.64f * x, .58f * z));
        }

        auto TriangleHeight(float a, float b, float c, float d, float u, float v) -> float
        {
            return u > v ? a + (b - a) * u + (c - b) * v : a + (c - d) * u + (d - a) * v;
        }

        // Fine ground cover sits on the triangulated ground, even near a bank
        // where the analytic height differs from its one-metre approximation.
        struct Plot
        {
            GrassGrid& grid;
            bool chapel;
            const Landscape* edits;

            auto GroundAt(float x, float z) const -> float
            {
                const int i = std::clamp(int(x), 0, 31), j = std::clamp(int(z), 0, 31);
                const float u = x - i, v = z - j;
                const auto& row = grid.samples[j];
                const auto& next = grid.samples[j + 1];
                const float a = row[i].height, b = row[i + 1].height, c = next[i + 1].height, d = next[i].height;
                return TriangleHeight(a, b, c, d, u, v);
            }
        };

        // A river triangle with extra edge samples can lie below the regular
        // grass grid. At each end of its edges and where they cross the grid
        // diagonal, compare both planes. A linear difference peaks at one
        // of these points. Leave the unsupported cell bare.
        void CheckSupport(GrassGrid& grid, int x, float origin, float step, const Vertex& a, const Vertex& b,
                          const Vertex& c)
        {
            const float za = (a.z - origin) / step, zb = (b.z - origin) / step, zc = (c.z - origin) / step;
            if (za == std::floor(za) && zb == std::floor(zb) && zc == std::floor(zc))
                return;
            const int z = std::clamp(int((za + zb + zc) / 3), 0, 31);
            auto& row = grid.samples[z];
            auto& next = grid.samples[z + 1];
            const float h0 = row[x].height, h1 = row[x + 1].height, h2 = next[x + 1].height, h3 = next[x].height;
            // a and b are on the left and right columns respectively.
            const V p{0, a.y, za - z}, q{1, b.y, zb - z}, r{c.x == a.x ? 0.f : 1.f, c.y, zc - z};
            auto detached = [&](V u, V v) {
                if (TriangleHeight(h0, h1, h2, h3, u.X(), u.Z()) > u.Y() + .06f)
                    return true;
                const float f = u.Z() - u.X(), g = v.Z() - v.X();
                if (f * g >= 0)
                    return false;
                const float t = f / (f - g);
                return std::lerp(h0, h2, std::lerp(u.X(), v.X(), t)) > std::lerp(u.Y(), v.Y(), t) + .06f;
            };
            if (detached(p, q) || detached(q, r) || detached(r, p))
            {
                row[x].density = row[x + 1].density = 0;
                next[x].density = next[x + 1].density = 0;
            }
        }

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
                    const auto edit = Edit(plot.edits, x, z);
                    const float y = channel.Height(z) + edit.raise;
                    const V normal =
                        Normal(V{west.Height(z, plot.edits) - east.Height(z, plot.edits), 1.3f,
                                 channel.Height(z - .65f, plot.edits) - channel.Height(z + .65f, plot.edits)});
                    auto mix = Surface(channel, z, y, normal.Y(), edit);
                    if (plot.chapel && ChapelFootprint(x, z))
                        mix.density = 0;
                    const V tint = Turf(channel, z, y, normal, mix);
                    // Non-positive wind keeps ground static in the shared vertex shader.
                    column[count++] = {z, Put(soil, V{x, y, z}, normal, tint, mix.path, mix.soil, -mix.density), ~0u};
                }
                // If an extra river sample displaced a regular point during
                // welding, project the point onto the remaining triangle edge.
                unsigned next = 0;
                for (int j = 0; j <= cells; ++j)
                {
                    const float z = tile.z + j * step;
                    while (column[next].z < z)
                        ++next;
                    const auto& b = soil.vertices[column[next].land];
                    GrassSample& sample = plot.grid.samples[j][i];
                    sample = {b.y, -b.wind};
                    if (z < b.z)
                    {
                        const auto& a = soil.vertices[column[next - 1].land];
                        const float t = (z - a.z) / (b.z - a.z);
                        sample = {std::lerp(a.y, b.y, t), -std::lerp(a.wind, b.wind, t)};
                    }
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
                        if (step >= 2 && (count > 33 || last > 33))
                            CheckSupport(plot.grid, i - 1, tile.z, step, soil.vertices[a.land], soil.vertices[b.land],
                                         soil.vertices[c.land]);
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
        void Stone(Model& rock, Dice& rng, V at, V size, float tilt, float light, float moss = 0)
        {
            constexpr int sides = 7;
            const float twist = rng.Next(0, Tau), rake = rng.Next(-.45f, .57f);
            const V tone = V{.173f, .157f, .129f} * light;
            const auto k = Put(rock, at + Up * size.Y(), Up, tone, moss);
            Put(rock, at - Up * size.Y(), Up * (-1.f), tone * .33f);
            for (int j = 0; j < sides; ++j)
            {
                const float a = twist + Tau * j / sides;
                const float x = std::cos(a), z = std::sin(a), span = rng.Next(.77f, 1.14f);
                const V side = Normal(V{x * size.Z(), .09f, z * size.X()});
                const V rim =
                    V{x * size.X(), size.Y() * (x * rake + .07f * z), z * size.Z() + x * size.X() * tilt} * span;
                const float value = rng.Next(.69f, 1.06f);
                const float foot = rng.Next(.68f, 1.12f);
                Put(rock, at + rim * foot - Up * (size.Y() * rng.Next(.74f, 1.13f)), side, tone * (.47f * value));
                const float patch = moss * std::clamp(.65f + .44f * z - .24f * x, 0.f, 1.f);
                Put(rock, at + rim + Up * (size.Y() * rng.Next(.19f, .81f)), side, tone * value, .38f * patch);
                const float cap = rng.Next(.48f, .89f);
                Put(rock, at + rim * cap + Up * (size.Y() * rng.Next(.77f, .99f)), Normal(Up + side * .44f),
                    tone * (value * 1.08f), patch);
            }
            for (int j = 0; j < sides; ++j)
            {
                const unsigned a = k + 2 + 3 * j, b = k + 2 + 3 * ((j + 1) % sides);
                Quad(rock, a, a + 1, b + 1, b);
                Quad(rock, a + 1, a + 2, b + 2, b + 1);
                rock.indices.insert(rock.indices.end(), {k, a + 2, b + 2, k + 1, b, a});
            }
        }

        // The river cuts through inclined beds. Unlike the loose stones below,
        // a bed has a continuous strike, angular joints and a worn lower lip.
        void Fracture(Model& rock, Dice& rng, V at, V size, float tilt, float light, float moss)
        {
            const float dip = .21f * Noise(at.X() * .047f, at.Y() * .085f) - .09f;
            const float fault = rng.Next(-.57f, .45f);
            const float slip = rng.Next(-.36f, .42f);
            const V tint = V{.207f, .192f, .17f} * light;
            const unsigned k = Put(rock, at - Up * size.Y(), Up * (-1.f), tint * .29f);
            for (unsigned i = 0; i < 5; ++i)
            {
                const float f = float(i) * .5f - 1;
                const float u = f + (std::abs(f) < 1 ? rng.Next(-.16f, .16f) : 0);
                const float chip = rng.Next(-.16f, .16f);
                const float x = u * size.X();
                const float h = size.Y() * (1 + chip);
                const float top = at.Y() + dip * x;
                const float face = size.Z() * (.81f + fault * u - .43f * u * u + chip);
                const float reach = at.Z() + tilt * x + face;
                const float turn = std::clamp((.88f * u - fault) * size.Z() / size.X() - tilt, -2.f, 2.f);
                const V wall = Normal(V{turn, -.05f + chip, 1});
                const V ledge = Normal(V{-dip, 1, .24f});
                const float value = .94f + .68f * chip;
                const float lichen = moss * std::clamp(.81f + .45f * u + chip, 0.f, 1.f);
                const unsigned p =
                    Put(rock, V{at.X() + x - slip * h, top - 1.28f * h, reach - .24f * size.Z()}, wall, tint * .31f);
                Put(rock, V{at.X() + x - .63f * slip * h, top - .64f * h, reach + chip}, wall, tint * (.75f * value));
                Put(rock, V{at.X() + x + .84f * slip * h, top + .73f * h, reach - slip * h}, wall, tint * value,
                    .27f * lichen);
                Put(rock, V{at.X() + x + slip * h, top + .96f * h, reach - slip * h - .13f * size.Z()}, ledge,
                    tint * 1.14f, lichen);
                Put(rock, V{at.X() + x, top + 1.03f * h, at.Z() + tilt * x - .44f * size.Z()}, ledge, tint * .81f,
                    lichen);
                if (i)
                {
                    for (unsigned j = 0; j < 4; ++j)
                        Quad(rock, p + j - 5, p + j, p + j + 1, p + j - 4);
                    rock.indices.insert(rock.indices.end(), {k, p, p - 5, k, p - 1, p + 4});
                }
                if (!i || i == 4)
                    for (unsigned j = 0; j < 4; ++j)
                        rock.indices.insert(rock.indices.end(), {k, p + j, p + j + 1});
            }
        }

        void Scree(const Tile& tile, Model& rock, const Landscape* edits)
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
                const float high = channel.Height(z - 3, edits);
                const float reach = rng.Next(-.68f, .96f) + 1.2f * Noise(x * .16f, .7f);
                const float low = channel.Height(z + 3, edits);
                for (float y = low; y < high;)
                {
                    const float h = std::min(high - y, .58f + 4.92f * std::pow(rng.Next(), 2.16f));
                    if (h < .2f)
                        break;
                    const float bed = Noise(.078f * x, .27f * y + .07f * x);
                    const float ledge = reach + bed * 1.24f + rng.Next(-.81f, .81f);
                    const float drift = .16f * (y - .52f * high) + rng.Next(-.83f, .83f);
                    const V size{rng.Next(1.51f, 4.95f), h * .69f, rng.Next(1.5f, 3.15f)};
                    const float light = (.93f + .26f * bed + rng.Next(-.22f, .13f)) * (.48f + .52f * Smooth(1, 11, y));
                    if (rng.Next() < .71f)
                    {
                        // Keep the bottom of every overhang embedded, even when
                        // the lip turns away from this column or erodes into a gully.
                        const Valley bank(x + drift);
                        const float lip = bank.river - bank.width - bank.toe;
                        const float slope = (y - low) / (high - low);
                        float anchor = lip + std::lerp(2.6f, -1.7f, slope) + ledge;
                        while (anchor > lip - 4 && bank.Height(anchor, edits) < y + .33f)
                            anchor -= .53f;
                        if (bank.Height(anchor, edits) >= y + .33f && !Edit(edits, bank.x, anchor).exclude)
                        {
                            const float tilt = (Valley(bank.x + 1).river - Valley(bank.x - 1).river) * .5f;
                            const float moss = Smooth(-.05f, .79f, bed + .3f * slope);
                            Fracture(rock, rng, V{bank.x, y + .46f * h, anchor}, size, tilt, light, moss);
                        }
                    }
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
                    const auto edit = Edit(edits, x, z);
                    const float height = Valley(x).Height(z) + edit.raise;
                    if (height < -r || edit.exclude)
                        continue;
                    const V size{r, r * rng.Next(.55f, 1.03f), r * .84f};
                    Stone(rock, rng, V{x, height - .22f * r, z}, size, .12f, rng.Next(.49f, 1.07f),
                          Smooth(.06f, .65f, height) * Smooth(.13f, .61f, r));
                    if (!tile.level && shore > -.1f && shore < 2)
                        for (int k = 0; k < 3; ++k)
                        {
                            const float a = x + .22f * k, b = z + rng.Next(-.3f, .3f), size = rng.Next(.04f, .16f);
                            if (!Edit(edits, a, b).exclude)
                                Stone(rock, rng, V{a, Valley(a).Height(b, edits), b}, V{size, size * .58f, size * .71f},
                                      0, .73f);
                        }
                }
            }
        }

        // A bark tube with splintered, lighter ends. The same geometry
        // persists into the parent tile for fallen trunks and branch stubs.
        void Limb(Model& wood, V start, V end, float radius, float taper, unsigned sides, float phase,
                  Model* section = nullptr)
        {
            const V delta = end - start, axis = Normal(delta);
            const V right = Normal(NGIN::Math::Cross(Up, axis)), top = NGIN::Math::Cross(axis, right);
            const V bark{.74f, .64f, .52f};
            auto& cap = section ? *section : wood;
            const V heart = section ? V{1.f, .94f, .86f} : V{1.9f, 1.42f, .98f};
            const float length = std::sqrt(NGIN::Math::Dot(delta, delta));
            const auto k = Put(cap, start, axis * (-1.f), heart, .5f, .5f);
            Put(cap, end, axis, heart, .5f, .5f);
            for (unsigned j = 0; j <= sides; ++j)
            {
                const float u = float(j) / sides, a = Tau * u + phase;
                const V n = top * std::cos(a) + right * std::sin(a);
                const float ridge = std::sin(3 * a + phase);
                const V rim = n * (radius * (1 + .1f * ridge));
                const float green = Smooth(.24f, .94f, n.Y()) * (.53f + .39f * ridge);
                const V tone = (bark + V{-.29f, .07f, -.21f} * green) * (.71f + .33f * n.Y() + .08f * ridge);
                const V a0 = start + rim + axis * (.17f * radius * ridge);
                const V a1 = end + rim * taper - axis * (.36f * radius * ridge);
                const auto p = Put(wood, a0, n, tone, u, 0);
                Put(wood, a1, n, tone, u, length * .64f);
                unsigned edge = p;
                if (section)
                {
                    // A planar chart isolates growth rings from the bark seam.
                    const float x = .5f + .49f * std::cos(a), y = .5f + .49f * std::sin(a);
                    edge = Put(cap, a0, axis * (-1.f), heart * .77f, x, y);
                    Put(cap, a1, axis, heart * .72f, x, y);
                }
                if (j)
                {
                    Quad(wood, p - 2, p, p + 1, p - 1);
                    cap.indices.insert(cap.indices.end(), {k, edge, edge - 2, k + 1, edge - 1, edge + 1});
                }
            }
        }

        void Deadwood(Model& wood, Model& section, float x, float z, float angle, float span, float r,
                      const Landscape* edits)
        {
            const V along{std::cos(angle), 0, std::sin(angle)};
            const V side{-along.Z(), 0, along.X()};
            auto anchor = [&](float t, float lift) {
                const float ax = x + along.X() * t, az = z + along.Z() * t;
                // A convex fold can sit above its coarser triangle. Settle
                // the log into both surfaces with the same world anchor.
                const float i = 2 * std::floor(ax * .5f), j = 2 * std::floor(az * .5f);
                const Valley west(i), east(i + 2);
                const float parent =
                    TriangleHeight(west.Height(j, edits), east.Height(j, edits), east.Height(j + 2, edits),
                                   west.Height(j + 2, edits), .5f * (ax - i), .5f * (az - j));
                return V{ax, std::min(Valley(ax).Height(az, edits), parent) + r * lift, az};
            };
            const V a = anchor(-span * .5f, .48f), b = anchor(span * .5f, .31f);
            if (std::abs(a.Y() - b.Y()) > .52f * span || std::min(a.Y(), b.Y()) < .18f ||
                Footfall(a.X(), a.Z()) > .05f || Footfall(b.X(), b.Z()) > .05f)
                return;
            Limb(wood, a, b, r, .62f, 9, angle, &section);
            for (int j = 0; j < 3; ++j)
            {
                const float lean = j % 2 ? -1.f : 1.f;
                const V joint = a + (b - a) * (.23f + .31f * j);
                const V fork = joint + (along * 1.14f + side * (lean * 1.1f) + Up * (1.46f + .47f * j)) * r;
                Limb(wood, joint, fork, r * .29f, .39f, 5, angle + j);
            }
        }

        // One seeded patch per eight-metre cell, shared across tile levels.
        // Place stone clusters along a common fracture, with the loose
        // fragments retained only at walking distance.
        void Patches(const Tile& tile, Model& rock, Model& wood, Model& section, bool chapel, const Landscape* edits)
        {
            for (int i = 0; i < int(tile.size); i += 8)
                for (int j = 0; j < int(tile.size); j += 8)
                {
                    Dice rng{Seed(int(tile.x) + i, int(tile.z) + j) ^ 0xb134f98eu};
                    const float x = tile.x + i + rng.Next(.4f, 7.6f), z = tile.z + j + rng.Next(.4f, 7.6f);
                    const auto edit = Edit(edits, x, z);
                    const float y = BasinHeight(x, z) + edit.raise;
                    if (edit.exclude || y < 1.6f || Footfall(x, z) > .01f || (chapel && ChapelFootprint(x, z, 3.f)))
                        continue;
                    const float woodiness = Woods(Valley(x), z, y, edit);
                    const float ridge = Smooth(94, 177, y);
                    const float bed = Noise(.052f * x, .062f * z);
                    const float angle = rng.Next(0, Tau);
                    if (rng.Next() < .32f * woodiness)
                    {
                        const float span = rng.Next(1.7f, 4.4f);
                        Deadwood(wood, section, x, z, angle, span, rng.Next(.12f, .29f), edits);
                        continue;
                    }
                    if (rng.Next() > .21f + .23f * woodiness + .35f * ridge + .19f * bed)
                        continue;
                    const float r = rng.Next(.31f, 1.21f) * (.66f + .48f * woodiness + 1.23f * ridge);
                    const float moss = Smooth(-.18f, .76f, .81f * woodiness + .64f * bed - .74f * ridge);
                    const int count = tile.level ? 2 : 5;
                    for (int n = 0; n < count; ++n)
                    {
                        const float t = r * n * (n % 2 ? -.62f : .62f);
                        const float a = x + std::cos(angle) * t, b = z + std::sin(angle) * t;
                        if (Footfall(a, b) > .1f || Edit(edits, a, b).exclude)
                            continue;
                        const float size = r * rng.Next(.72f, 1.13f) / (1 + .74f * n);
                        const float sy = size * rng.Next(.48f, 1.08f);
                        const V p{a, Valley(a).Height(b, edits) - .29f * sy, b};
                        const V scale{size, sy, size * rng.Next(.64f, 1.13f)};
                        Stone(rock, rng, p, scale, bed * .52f, rng.Next(.68f, 1.08f), moss);
                    }
                }
            // The trail turns between a fallen alder and a mossy boulder.
            if (tile.x <= -66 && tile.x + tile.size > -66 && tile.z <= 84 && tile.z + tile.size > 84)
            {
                if (!Edit(edits, -66, 84).exclude)
                    Deadwood(wood, section, -66, 84, -.23f, 4.6f, .37f, edits);
                Dice rng{170819};
                if (!Edit(edits, -67, 89.6f).exclude)
                    Stone(rock, rng, V{-67, Valley(-67).Height(89.6f, edits) - .15f, 89.6f}, V{.88f, .76f, .74f},
                          -.24f, .89f, .94f);
            }
        }

        // Keep a narrow gutter around each 3 x 2 leaf scan. Subdivide along
        // the midrib so leaves curl without shearing their texture.
        template <class Draw> void OakLeaf(Model& out, unsigned cell, Draw draw)
        {
            const unsigned k = unsigned(out.vertices.size());
            for (unsigned j = 0; j < 3; ++j)
                for (unsigned i = 0; i < 3; ++i)
                {
                    const float along = j * .5f, across = i * .5f;
                    const float u = (cell % 3 + .014f + .972f * across) / 3,
                                v = (cell / 3 + .939f - .924f * along) * .5f;
                    draw(along, 2 * across - 1, u, v);
                    const unsigned q = k + 3 * j + i;
                    if (i && j)
                        Quad(out, q - 4, q - 3, q, q - 1);
                }
        }

        // Gravel collects at the edges of the worn trail. Put crumpled leaves
        // on the actual triangle surface so that they follow the camber.
        void Litter(const Tile& tile, const Plot& plot, Model& rock, Model& wood, Model& fallen)
        {
            Dice rng{Seed(int(tile.x) + 337, int(tile.z) - 523)};
            for (int i = 0; i < 32; ++i)
                for (int j = 0; j < 32; ++j)
                {
                    const float u = i + rng.Next(), v = j + rng.Next();
                    const float x = tile.x + u, z = tile.z + v, y = plot.GroundAt(u, v);
                    const float path = Footfall(x, z);
                    const auto edit = Edit(plot.edits, x, z);
                    const float shade = Woods(Valley(x), z, y, edit);
                    if (y < 1.6f || edit.exclude || rng.Next() > .035f + shade * .12f + path * .84f ||
                        (plot.chapel && ChapelFootprint(x, z)))
                        continue;
                    const float r = rng.Next(.042f, .195f) * (1 - .68f * path);
                    if (rng.Next() < .52f)
                    {
                        const float light = rng.Next(.38f, .9f);
                        Stone(rock, rng, V{x, y - .16f * r, z}, V{r, r * .49f, r * .63f}, .12f, light);
                    }
                    if (rng.Next() < .14f * (path + shade))
                    {
                        const float a = rng.Next(-.49f, .49f), b = rng.Next(-.38f, .38f);
                        if (a * a + b * b > .025f)
                            Limb(wood, V{x, y + .009f, z}, V{x + a, plot.GroundAt(u + a, v + b) + .006f, z + b}, .016f,
                                 .43f, 4, b);
                    }
                    if (y > 161)
                        continue;
                    const int count = int(rng.Next(1, 6));
                    for (int k = 0; k < count; ++k)
                    {
                        const float a = rng.Next(0, Tau), length = rng.Next(.035f, .093f);
                        const float dx = std::cos(a) * length, dz = std::sin(a) * length;
                        const float ox = u + rng.Next(-.36f, .36f), oz = v + rng.Next(-.36f, .36f);
                        const float age = rng.Next();
                        const V color = V{.38f, .085f, .097f} + V{.47f, .18f, .17f} * age;
                        const unsigned cell = unsigned(a * 6 / Tau) % 6;
                        OakLeaf(fallen, cell, [&](float t, float side, float s, float v) {
                            const float along = 2 * t - 1, across = .69f * side;
                            const float du = along * dx - across * dz, dv = along * dz + across * dx;
                            const float curl = .005f + length * (.11f * std::abs(side) + .19f * t * t * age);
                            const V p{tile.x + ox + du, plot.GroundAt(ox + du, oz + dv) + curl, tile.z + oz + dv};
                            const V n = Normal(Up + V{dz, 0, -dx} * (side * .27f / length));
                            Put(fallen, p, n, color * (.63f + .24f * t + .11f * side), s, v);
                        });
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
            const unsigned k = Plant(flowers, root, axis * .0035f, Up, green, 0);
            Plant(flowers, root, axis * (-.0035f), Up, green, 0);
            Plant(flowers, root, top - axis * .003f, Up, green, h);
            Plant(flowers, root, top + axis * .003f, Up, green, h);
            Quad(flowers, k, k + 1, k + 2, k + 3);
            const V light = Normal(Up + axis * .54f);
            const V side{axis.Z(), 0, -axis.X()};
            const V tone = rng.Next() < .29f ? V{.88f, .84f, .71f} : V{.84f, .41f, .026f};
            const float radius = rng.Next(.022f, .049f);
            const unsigned centre = Plant(flowers, root, top, light, V{.49f, .193f, .012f}, h);
            for (unsigned j = 0; j < 5; ++j)
            {
                const float a = angle + Tau * j / 5;
                const V stem = (axis - Up * .54f) * std::cos(a) + side * std::sin(a);
                const V across = side * std::cos(a) - (axis - Up * .54f) * std::sin(a);
                const float curl = rng.Next();
                const V tip = top + stem * (radius * (.78f + .31f * curl)) + light * (.003f + .019f * curl);
                const unsigned p = Plant(flowers, root, tip - across * (radius * .39f), light, tone, h);
                Plant(flowers, root, tip + stem * (.21f * radius), Normal(light - stem * .21f), tone * 1.04f, h);
                Plant(flowers, root, tip + across * (radius * .37f), light, tone * .85f, h);
                Quad(flowers, centre, p, p + 1, p + 2);
            }
        }

        void Rosette(Model& leaves, Dice& rng, V root, float angle)
        {
            const float size = rng.Next(.09f, .29f);
            for (int j = 0; j < 5; ++j)
            {
                const float a = angle + j * 2.39996f;
                const V d{std::sin(a), 0, std::cos(a)}, side{d.Z(), 0, -d.X()};
                const V tone = V{.21f, .31f, .29f} * rng.Next(.51f, 1.21f);
                const float span = size * rng.Next(.78f, 1.31f);
                const float lift = rng.Next(.54f, 1.13f);
                const auto cell = unsigned(rng.Next() * 6);
                OakLeaf(leaves, cell, [&](float t, float across, float u, float v) {
                    const float fold = .092f * std::abs(across);
                    const V p = d * (span * t) + side * (span * .34f * across) +
                                Up * (span * (t * (lift + 1.12f * (1 - t)) + fold));
                    const V n = Normal(Up + d * (2.24f * t - lift - 1.12f) - side * (.29f * across));
                    Put(leaves, root + p, n, tone * (.43f + .59f * t), u, v, span * t * .42f);
                });
            }
        }

        // Alternating leaflets on three arching fronds in the damper patches.
        void Fern(Model& m, V root, float angle, float size)
        {
            for (int j = 0; j < 3; ++j)
            {
                const float a = angle + j * 2.0944f;
                const V d{std::sin(a), 0, std::cos(a)}, side{d.Z(), 0, -d.X()};
                const float h = size * (.87f + .09f * j);
                const V green{.071f, .19f, .032f};
                const auto k = Plant(m, root, V{0, 0, 0}, Up, green * .29f, 0);
                for (int l = 1; l <= 7; ++l)
                {
                    const float t = l / 7.f;
                    const V n = Normal(Up + d * (1.9f * t - 1.1f));
                    const V shade = green * (.52f + .67f * t);
                    const V p = d * (h * t) + Up * (h * t * (1.92f - 1.17f * t));
                    const V wing = side * (h * .22f * std::sin(2.94f * t));
                    const V tip = p + d * (.076f * h) + Up * (.059f * h);
                    const auto mid = Plant(m, root, p, n, shade * .88f, t * h);
                    Plant(m, root, tip + wing, Normal(n + side * .37f), shade * 1.12f, t * h);
                    Plant(m, root, tip - wing, Normal(n - side * .37f), shade, t * h);
                    const unsigned last = l == 1 ? k : mid - 3;
                    m.indices.insert(m.indices.end(), {last, mid, mid + 1, last, mid + 2, mid});
                }
            }
        }

        void Cover(const Tile& tile, const Plot& plot, Model& flowers, Model& leaves)
        {
            flowers.vertices.reserve(5600);
            flowers.indices.reserve(10100);
            // Keep ground herbs independent of grass density and draw distance.
            // Each square has its own seeds, so edits to a patch stay local.
            for (int i = 0; i < 32; ++i)
                for (int j = 0; j < 32; ++j)
                {
                    Dice rng{Seed(int(tile.x) + i, int(tile.z) + j) ^ 0x54f39873u};
                    const float u = i + rng.Next(), v = j + rng.Next();
                    const float y = plot.GroundAt(u, v);
                    if (y < .14f || y > 172)
                        continue;
                    const float x = u + tile.x, z = v + tile.z;
                    const auto edit = Edit(plot.edits, x, z);
                    if (edit.exclude || (plot.chapel && ChapelFootprint(x, z)))
                        continue;
                    const float patch = Noise(.29f * x, .37f * z);
                    const float path = Footfall(x, z);
                    const float slope = std::hypot(plot.GroundAt(u + .5f, v) - y, plot.GroundAt(u, v + .5f) - y);
                    if (path > .61f || slope > .45f)
                        continue;
                    const float shade = Woods(Valley(x), z, y, edit);
                    const float damp = std::max(1 - Smooth(0, 4, y), shade);
                    const float h = rng.Next(.36f, .71f) * (1 - .61f * path);
                    const V root{x, y - .017f, z};
                    if (rng.Next() < .58f * Smooth(-.31f, .54f, patch) * (1 - .87f * damp) * edit.cover)
                    {
                        Blossom(flowers, rng, root, h);
                        if (patch > .17f)
                        {
                            const float a = u + rng.Next(-.29f, .29f), b = v + rng.Next(-.29f, .29f);
                            Blossom(flowers, rng, V{a + tile.x, plot.GroundAt(a, b) - .017f, b + tile.z}, h * .76f);
                        }
                    }
                    else if (rng.Next() < (.08f + .21f * damp) * Smooth(.32f, -.46f, patch) * edit.cover)
                    {
                        const float angle = rng.Next(0, Tau);
                        if (patch < -.21f && damp > .27f)
                            Fern(flowers, root, angle, h + .14f);
                        else
                            Rosette(leaves, rng, root, angle);
                    }
                }
        }

    } // namespace

#include "WorldGround.inl"

    auto BasinHeight(float x, float z) -> float
    {
        return Valley(x).Height(z);
    }

    auto BasinHeight(float x, float z, const Landscape& edits) -> float
    {
        if (edits.world.id) return GroundAt(x, z, edits).height;
        const float i = std::floor(x), j = std::floor(z);
        const Valley west(i), east(i + 1);
        return TriangleHeight(west.Height(j, &edits), east.Height(j, &edits), east.Height(j + 1, &edits),
                              west.Height(j + 1, &edits), x - i, z - j);
    }

    auto GrassDensity(float x, float z) -> float
    {
        const Valley channel(x);
        const V normal = Normal(V{Valley(x - .65f).Height(z) - Valley(x + .65f).Height(z), 1.3f,
                                  channel.Height(z - .65f) - channel.Height(z + .65f)});
        return Surface(channel, z, channel.Height(z), normal.Y()).density;
    }

    auto BasinWoods(float x, float z) -> float
    {
        float height;
        return BasinWoods(x, z, height);
    }

    auto BasinWoods(float x, float z, float& height) -> float
    {
        return BasinWoods(x, z, height, {});
    }

    auto BasinWoods(float x, float z, float& height, const NGIN::Scene::Surface& edit) -> float
    {
        const Valley channel(x);
        height = channel.Height(z) + edit.raise;
        return Woods(channel, z, height, edit);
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
            for (int i = 0; i < 57; ++i)
            {
                const float root = rng.Next(21, 235);
                const float bend = rng.Next(-78, 74) + (root - 128) * .21f;
                const float arch = rng.Next(-27, 29);
                const float h = rng.Next(254, 506) * (1 - .13f * std::abs(root - 128) / 128.f);
                const float width = rng.Next(1.03f, 4.31f);
                const float value = rng.Next(194, 247);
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

    void BuildBasin(const Tile& tile, Geometry& geometry, GrassGrid* grid, bool chapel, const Landscape* edits)
    {
        if (edits && edits->world.id)
        {
            std::array<WorldVertex, 33 * 33> data;
            const float step = tile.size / 32;
            for (int j = 0; j <= 32; ++j)
                for (int i = 0; i <= 32; ++i)
                    data[j * 33 + i] = SampleGround(tile.x + i * step, tile.z + j * step, *edits);
            BuildWorldGround(tile, geometry, grid, data);
            return;
        }
        // Do not share PRNG state between jobs. A tile rebuilt after eviction
        // must agree with the original regardless of its neighbours' order.
        geometry.models.reserve(geometry.models.size() + 7);
        auto layer = [&](unsigned id) -> Model& {
            auto& m = geometry.models.emplace_back();
            m.id = id;
            m.worldSpace = true;
            return m;
        };
        auto& soil = layer(115);
        auto& water = layer(117);
        GrassGrid local;
        Plot plot{grid ? *grid : local, chapel, edits};
        Ground(tile, soil, water, plot);
        if (water.indices.empty())
            geometry.models.pop_back();
        const auto firstDetail = geometry.models.size();
        auto& rock = layer(116);
        Scree(tile, rock, edits);
        if (tile.level <= 1)
        {
            auto& wood = layer(101);
            auto& section = layer(121);
            Patches(tile, rock, wood, section, chapel, edits);
            if (!tile.level)
            {
                auto& flowers = layer(107);
                auto& leaves = layer(120);
                leaves.vertices.reserve(4700);
                leaves.indices.reserve(12500);
                Cover(tile, plot, flowers, leaves);
                Litter(tile, plot, rock, wood, leaves);
            }
        }
        auto& models = geometry.models;
        models.erase(std::remove_if(models.begin() + firstDetail, models.end(),
                                    [](const Model& m) { return m.indices.empty(); }),
                     models.end());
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
                              Point{9, -5, 36, -8, 1.10f, -.39f},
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

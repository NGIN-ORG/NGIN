#include "Canopy.hpp"
#include "WorldPage.hpp"
#include <NGIN/Scene/Placement.hpp>
#include "Basin.hpp"
#include "Chapel.hpp"
#include <NGIN/Renderer/Terrain/Radiance.hpp>
#include <NGIN/Renderer/Terrain/Tile.hpp>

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
    using namespace NGIN::Renderer::Terrain;
    namespace
    {
        using V = NGIN::Math::Vector3F;
        using NGIN::Scene::Biome;
        using NGIN::Scene::Landscape;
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
            Biome biome{Biome::Natural};
            float scale{1};
            bool directed{};
            float slopeX{}, slopeZ{};
        };

        auto FromRecord(const WorldTree& t) -> Site
        {
            return {t.x, t.y, t.z, t.key, unsigned(t.scale > 0), t.biome, t.scale, true, t.slopeX, t.slopeZ};
        }

        auto Sample(int i, int j, bool stress, bool chapel, const Landscape* edits) -> Site
        {
            if (edits && edits->world.id)
                return FromRecord(SampleTree(i, j, *edits));
            const auto key = Mix(unsigned(i) * 0x5bc80b93u ^ unsigned(j) * 0x79a653d1u ^ 0x75fb677eu);
            Dice random{key};
            const float x = 4 * i + random.Roll(.32f, 3.68f), z = 4 * j + random.Roll(.32f, 3.68f);
            if (chapel && ChapelFootprint(x, z, 4.5f))
                return {};
            if (stress)
                return {x, BasinHeight(x, z), z, key, LoadCount(i, j)};
            const auto edit = edits ? edits->Sample(x, z) : NGIN::Scene::Surface{};
            if (edit.exclude)
                return {};
            float y{};
            const auto occupied = random.Roll() < BasinWoods(x, z, y, edit);
            const auto biome = random.Roll() < edit.biomeWeight ? edit.biome : Biome::Natural;
            return {x, y, z, key, unsigned(occupied), biome};
        }

        // Use the entire persistent ID so moving a tree preserves its shape.
        auto Plant(const NGIN::Scene::TreePlacement& t, const Landscape& edits) -> Site
        {
            if (edits.world.id)
                return FromRecord(PlantedTree(t, edits));
            const auto key = Mix(unsigned(t.id) ^ Mix(unsigned(t.id >> 32) + 0x7ad23f59u));
            const auto biome = t.species == NGIN::Scene::Tree::Spruce ? Biome::Spruce
                               : t.species == NGIN::Scene::Tree::Birch ? Biome::Birch
                                                                       : Biome::Autumn;
            return {t.x, BasinHeight(t.x, t.z, edits), t.z, key, 1, biome, t.scale};
        }

        template<class Visit> void OrderedPlants(const Tile& tile, std::span<const WorldTree> trees, Visit visit)
        {
            std::vector<const WorldTree*> plants;
            for (const auto& t : trees)
                if (t.planted && t.x >= tile.x && t.x < tile.x + tile.size &&
                    t.z >= tile.z && t.z < tile.z + tile.size)
                    plants.push_back(&t);
            std::ranges::sort(plants, {}, &WorldTree::planted);
            for (const auto* t : plants) visit(FromRecord(*t));
        }

        // The same half-open owner is used by every raster LOD and the ray scene.
        template <class Visit> void Planted(const Tile& tile, const Landscape* edits, Visit visit)
        {
            if (!edits)
                return;
            std::vector<WorldTree> records;
            for (const auto& t : edits->trees)
            {
                if (t.x < tile.x || t.x >= tile.x + tile.size || t.z < tile.z || t.z >= tile.z + tile.size)
                    continue;
                if (edits->world.id)
                    records.push_back(PlantedTree(t, *edits));
                else
                    visit(Plant(t, *edits));
            }
            if (!records.empty()) OrderedPlants(tile, records, visit);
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
            Model bark, fronds, crown, leaves, smooth;
            Stand()
            {
                bark.id = 101;
                fronds.id = 102;
                crown.id = 114;
                leaves.id = 118;
                smooth.id = 119;
            }

            void Append(Geometry& geometry)
            {
                for (auto* part : {&bark, &smooth, &fronds, &crown, &leaves})
                    if (!part->indices.empty())
                    {
                        part->worldSpace = true;
                        geometry.models.push_back(std::move(*part));
                    }
            }
        };

        enum class Species
        {
            Oak,
            Alder,
            Poplar,
            Spruce
        };

        struct Tree
        {
            V root, tint, bark, lean;
            float height, radius, turn, age;
            Species species;
            unsigned key;
        };

        auto Sapling(const Site& site, bool stress) -> Tree
        {
            Dice d{Mix(site.key)};
            const auto y = site.y;
            // Long, pale riparian crowns, open grown oaks and slimmer dark
            // columnar trees on high ground. Mix individuals within a stand.
            const float habit = d.Roll() + std::clamp(y * .0028f, 0.f, .38f);
            const bool spruce = site.biome == Biome::Spruce, birch = site.biome == Biome::Birch,
                       maple = site.biome == Biome::Autumn;
            const bool pale = birch || (!spruce && !maple && habit < .28f);
            const bool narrow = spruce || (!maple && !birch && habit > .92f);
            const float age = d.Roll();
            const float h =
                stress ? d.Roll(6.7f, 9.1f) : (3.4f + 9.8f * std::sqrt(age)) * (narrow ? 1.18f : 1.f) * site.scale;
            const float r = stress ? 3.7f : h * d.Roll(.33f, .49f) * (narrow ? .56f : pale ? .78f : 1);
            const auto species = spruce   ? Species::Spruce
                                 : narrow ? Species::Poplar
                                 : pale   ? Species::Alder
                                          : Species::Oak;
            const V color = maple    ? V{4.8f, .61f, .45f}
                            : spruce ? V{.44f, .61f, .91f}
                            : narrow ? V{.63f, .73f, 1.04f}
                            : pale   ? V{1.15f, 1.03f, 1.39f}
                                     : V{.88f, .92f, .97f};
            const auto tint = color * d.Roll(.70f, 1.16f);
            const auto turn = d.Roll(0, Tau);
            const V bark = birch    ? V{1.54f, 1.51f, 1.44f}
                           : pale   ? V{.37f, .34f, .29f}
                           : narrow ? V{.55f, .52f, .58f}
                                    : V{.37f, .30f, .26f};
            const V lean = Axis(turn) * (r * d.Roll(.08f, .28f));
            return {V{site.x, y - .21f, site.z}, tint, bark, lean, h, r, turn, age, species, site.key};
        }

        // The entire silhouette must fit inside the proxy. Inscribing the
        // vertices in the crown would clip the fringe into a hard polygon.
        void Tuft(Model& m, V at, V dir, float elevation, float radius, float rise, V color)
        {
            const V right{dir.Z(), 0, -dir.X()};
            const V outward = Unit(dir + Up * elevation);
            const V vertical = NGIN::Math::Cross(outward, right);
            const auto k = VertexAt(m, at + outward * (.14f * std::min(radius, rise)), Unit(outward + Up * .44f), color,
                                    .5f, .405f, .19f);
            for (unsigned j = 0; j < 4; ++j)
            {
                const float u = j == 0 || j == 3 ? -1.f : 1.f, v = j < 2 ? -1.f : 1.f;
                const V span = right * (radius * u) + vertical * (rise * v);
                const V n = Unit(span + outward * (radius * .72f) + Up * (radius * .73f));
                VertexAt(m, at + span, n, color * (.93f + .21f * v), .5f + .497f * u, .405f - .404f * v,
                         .18f + .07f * v);
                m.indices.insert(m.indices.end(), {k, k + j + 1, k + 1 + (j + 1) % 4});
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

        // A branch changes direction at the fork. The rings on either
        // side share the same elbow so no cracks open up along the bend.
        void Limb(Model& wood, V base, V elbow, V end, V tangent, V tint, float radius, float tip, unsigned sides)
        {
            const V a = elbow - base, b = end - elbow;
            const float distance = std::sqrt(NGIN::Math::Dot(a, a));
            const std::array positions{base, elbow, end};
            const std::array directions{a, end - base, b};
            const std::array widths{radius, radius * .61f, tip};
            const std::array lengths{0.f, distance, distance + std::sqrt(NGIN::Math::Dot(b, b))};
            for (unsigned ring = 0; ring < 3; ++ring)
            {
                const V x = Unit(NGIN::Math::Cross(directions[ring], tangent));
                const V z = Unit(NGIN::Math::Cross(x, directions[ring]));
                for (unsigned j = 0; j <= sides; ++j)
                {
                    const float u = float(j) / sides;
                    const V n = x * std::cos(Tau * u) + z * std::sin(Tau * u);
                    const auto k = VertexAt(wood, positions[ring] + n * widths[ring], n, tint * (.78f + .11f * ring),
                                            u * std::min(1.f, Tau * radius), lengths[ring] * .66f);
                    if (ring && j)
                    {
                        const unsigned p = k - sides - 1;
                        wood.indices.insert(wood.indices.end(), {p - 1, p, k, k, k - 1, p - 1});
                    }
                }
            }
        }

        // Slender shoots end in a point underneath the terminal leaves.
        void Shoot(Model& wood, V base, V end, V tint, float width)
        {
            const V along = end - base;
            const V x = Unit(NGIN::Math::Cross(along, Up));
            const V z = Unit(NGIN::Math::Cross(x, along));
            const auto k =
                VertexAt(wood, end, Unit(along), tint, width, .55f * std::sqrt(NGIN::Math::Dot(along, along)));
            for (unsigned j = 0; j < 3; ++j)
            {
                const auto n = x * std::cos(Tau * j / 3) + z * std::sin(Tau * j / 3);
                VertexAt(wood, base + n * width, n, tint * .8f, j * width, 0);
                wood.indices.insert(wood.indices.end(), {k, k + 1 + j, k + 1 + (j + 1) % 3});
            }
        }

        // The scan contains six leaves, three across, with petioles at the
        // bottom of each cell. Alternate the sides of each lateral shoot.
        void Spray(Model& out, Dice& d, V base, V direction, V tint, unsigned count)
        {
            const auto side = Unit(NGIN::Math::Cross(direction, Up));
            for (unsigned i = 0; i < count; ++i)
            {
                const float t = float(i + 1) / count;
                const V p = base + direction * t;
                const float spread = d.Roll(.29f, .69f) * (i % 2 ? -1.f : 1.f);
                const V reach = Unit(direction + side * spread + Up * d.Roll(-.34f, .19f));
                const V right = Unit(NGIN::Math::Cross(reach, Up));
                const V width = Unit(right + NGIN::Math::Cross(right, reach) * d.Roll(-.82f, .82f));
                const V n = Unit(NGIN::Math::Cross(width, reach));
                const auto length = d.Roll(.132f, .251f);
                const auto k = unsigned(out.vertices.size());
                const V c = tint * d.Roll(.23f, .47f);
                const auto cell = unsigned(d.Roll() * 6);
                // Fold around the midrib and twist the leaf tip. Keep the
                // petiole still at its point of attachment on the shoot.
                const auto twist = .16f * spread;
                for (int j = 0; j < 6; ++j)
                {
                    const auto a = float(j / 2) * .5f, b = float(j % 2);
                    const auto edge =
                        width * ((a - .5f) * .7f) + n * (std::abs(a - .5f) * .19f + b * ((a - .5f) * twist - .08f));
                    VertexAt(out, p + (reach * b + edge) * length, Unit(n + width * (.5f - a) + reach * (b * .19f)), c,
                             (cell % 3 + .014f + a * .972f) / 3, (cell / 3 + .939f - b * .924f) * .5f,
                             b * (.12f + .25f * t));
                }
                Quad(out, k);
                Quad(out, k + 2);
            }
        }

        // The four quadrants of SprayCook carry branched oak sprays.
        // Follow a twisting limb, folding the shoots on either side of
        // its spine. Both tiers share the same root and terminal curve.
        void Bough(Model& out, Dice& d, V base, V shoot, float width, V tint, bool curve = false)
        {
            const auto across = Unit(NGIN::Math::Cross(shoot, Up));
            const auto roll = d.Roll(-1.17f, 1.17f);
            const auto right = across * std::cos(roll) + Unit(NGIN::Math::Cross(across, shoot)) * std::sin(roll);
            const auto back = Unit(NGIN::Math::Cross(right, shoot));
            const float length = std::sqrt(NGIN::Math::Dot(shoot, shoot));
            width = std::min(.93f * width, 1.16f * length);
            const unsigned slot = unsigned(d.Roll() * 4);
            const auto twist = (slot % 2 ? -.65f : .65f) + .21f * roll;
            const unsigned steps = curve ? 3 : 1;
            for (unsigned row = 0; row <= steps; ++row)
            {
                const float t = float(row) / steps;
                const auto arch = (back + Up * .62f) * (width * .53f * t * (1 - t));
                const float c = std::cos(t * twist), s = std::sin(t * twist);
                const auto tangent = right * c + back * s, normal = back * c - right * s;
                for (unsigned j = 0; j < 3; ++j)
                {
                    const float u = j * .5f;
                    const auto edge = (tangent * (u - .5f) - normal * (std::abs(u - .5f) * (.34f + .28f * t))) * width;
                    const auto n = Unit(edge + shoot * (.27f + .42f * t) + (Up * .35f + normal * .22f) * width);
                    const auto index =
                        VertexAt(out, base + shoot * t + arch + edge, n, tint * (.39f + .44f * t),
                                 (slot % 2) * .5f + .004f + u * .492f, (slot / 2) * .5f + .495f - t * .491f, .28f * t);
                    if (row && j)
                        out.indices.insert(out.indices.end(),
                                           {index - 4, index - 3, index, index, index - 1, index - 4});
                }
            }
        }

        void Mature(Stand& meshes, const Tree& tree, const Site& site, bool close, const Landscape* edits)
        {
            const auto& [root, tint, bark, lean, h, r, turn, age, species, key] = tree;
            const bool oak = species == Species::Oak, alder = species == Species::Alder;
            const float radius = h * (oak ? .023f : alder ? .018f : .015f) * (.77f + .41f * age);
            const auto sweep = Axis(turn + 1.57f) * (radius * (oak ? 1.08f : .53f));
            auto center = [&](float t) {
                return root + Up * (h * t) + lean * (t * t) + sweep * (std::sin(t * Tau) * (.53f + .47f * age));
            };
            const unsigned sides = close ? 10 : 4;
            constexpr std::array heights{0.f, .04f, .13f, .27f, .46f, .64f, .82f};
            constexpr std::array widths{1.84f, 1.34f, 1.f, .85f, .74f, .51f, .12f};
            auto& wood = oak ? meshes.bark : meshes.smooth;
            unsigned prev{};
            for (unsigned j = 0; j < heights.size(); j += close ? 1 : 3)
            {
                const auto t = heights[j];
                const auto ring = unsigned(wood.vertices.size());
                const auto pivot = center(t);
                for (unsigned i = 0; i <= sides; ++i)
                {
                    const float u = float(i) / sides, a = turn + u * Tau + .52f * t;
                    const float ridge = .5f + .5f * std::sin(4 * a + turn);
                    const float relief = .91f + ridge * (.14f + .28f * (1.f - t) * (1.f - t));
                    const V n = Axis(a);
                    VertexAt(wood, pivot + n * (radius * widths[j] * relief), n,
                             bark * (.58f + .14f * ridge + .46f * std::min(t * 6, 1.f)), u, h * t * .66f);
                    if (i && j)
                    {
                        const unsigned k = ring + i, p = prev + i;
                        wood.indices.insert(wood.indices.end(), {p - 1, p, k, k, k - 1, p - 1});
                    }
                }
                prev = ring;
            }
            if (close)
            {
                auto ground = [&](V p) {
                    if (site.directed)
                        return site.y + (p.X() - site.x) * site.slopeX + (p.Z() - site.z) * site.slopeZ;
                    return BasinHeight(p.X(), p.Z()) + (edits ? edits->Sample(p.X(), p.Z()).raise : 0.f);
                };
                // Root flares bend down to the actual slope. Older trees
                // throw more and wider buttresses, sometimes with a spur.
                Dice roots{Mix(key + 2971)};
                const unsigned count = 3 + unsigned(age * 3) + (alder ? 1u : 0u);
                for (unsigned j = 0; j < count; ++j)
                {
                    const V axis = Axis(turn + j * Tau / count + roots.Roll(-.26f, .26f));
                    const V side = NGIN::Math::Cross(Up, axis);
                    const float length = radius * roots.Roll(4.f, 7.8f);
                    const auto mid = root + axis * (length * .42f) + side * (radius * roots.Roll(-.64f, .64f));
                    const auto elbow = V{mid.X(), ground(mid) + radius * .42f, mid.Z()};
                    auto tip = root + axis * length;
                    tip = V{tip.X(), ground(tip) - .08f, tip.Z()};
                    const auto collar = root + Up * (.21f + radius * roots.Roll(1.87f, 3.8f));
                    Limb(wood, collar, elbow, tip, side, bark * .78f, radius * roots.Roll(.62f, .98f), radius * .13f,
                         4);
                    if (roots.Roll() < age)
                    {
                        auto end = tip + side * (radius * roots.Roll(1.31f, 2.77f));
                        end = V{end.X(), ground(end) - .05f, end.Z()};
                        Shoot(wood, elbow, end, bark * .69f, radius * .35f);
                    }
                }
            }

            // Tapered, descending whorls share the spray atlas with the
            // broadleaf species. Both detail levels use the same axes.
            if (species == Species::Spruce)
            {
                Dice d{Mix(key + 1779)};
                Stem(wood, center(.80f), center(.98f), Axis(turn), bark, radius * .18f, .008f, 4);
                for (unsigned j = 0; j < 52; ++j)
                {
                    const auto axis = Axis(turn + j * 2.4f + d.Roll(-.24f, .24f));
                    const float t = .19f + .78f * j / 51.f;
                    const float span = r * (1.14f - t) * d.Roll(.78f, 1.21f);
                    const auto base = center(t);
                    const auto shoot = (axis - Up * d.Roll(.04f, .29f)) * span;
                    Bough(meshes.fronds, d, base, shoot, span * 1.16f, tint, close);
                    if (close)
                        Shoot(wood, base, base + shoot * .75f, bark, radius * .19f);
                }
                return;
            }

            // Oak limbs sweep out horizontally. Alder branches hang over
            // the bank. Poplar limbs rise steeply alongside the trunk.
            // Both levels use the same end rings on every primary spray.
            const unsigned boughs = 6 + unsigned(age * 4);
            const float start = (oak ? .39f : alder ? .37f : .47f) + .067f * (1.f - age);
            const float slope = alder ? -.058f : oak ? 0.f : .072f;
            for (unsigned j = 0; j < boughs; ++j)
            {
                Dice random{Mix(key + 2309 * j)};
                const bool leader = j + 2 >= boughs;
                const float a = turn + j * 2.399963f + random.Roll(-.28f, .28f);
                const auto axis = Axis(a);
                const auto side = NGIN::Math::Cross(Up, axis);
                const auto t = leader ? random.Roll(.75f, .835f)
                                      : std::lerp(start, .687f, float(j) / (boughs - 2)) + random.Roll(-.046f, .046f);
                const auto reach = r * (leader ? random.Roll(.13f, .29f) : random.Roll(.39f, .64f));
                const auto width = r * random.Roll(.52f, .75f);
                const auto position = center(t) + axis * reach;
                const V color = tint * random.Roll(.82f, 1.08f);
                const float rise = oak ? .153f : alder ? .17f : .238f;
                const V base = center(t - rise);
                const float run = reach * random.Roll(.41f, .84f);
                const float bend = reach * random.Roll(-.27f, .27f);
                const V knee = base + axis * run + side * bend + Up * (h * rise * random.Roll(.37f, .71f));
                for (int l = 0; l < 3; ++l)
                {
                    const float lateral = (l % 2 ? 1.f : -1.f) * random.Roll(.32f, .92f);
                    // Cup the outer sprays around a raised spine. Alternate
                    // the high flank to break up parallel layers in profile.
                    const float flank = (j % 2 ? 1.f : -1.f) * lateral;
                    const float lift = l == 0 ? random.Roll(.115f, .19f)
                                             : random.Roll(-.075f, .10f) + .065f * flank + slope;
                    const V tip = position + side * (width * (l == 0 ? 0.f : lateral)) +
                                  axis * (width * random.Roll(.32f, .97f)) + Up * (h * lift);
                    Bough(meshes.fronds, random, knee, tip - knee, width * (leader ? 1.92f : 1.63f), color, close);
                    // Carry an actual tapering twig up through the central
                    // spray. Its position and leaf fan agree at both LODs.
                    if (l == 0)
                        Shoot(wood, knee, knee + (tip - knee) * .74f, bark, radius * .15f);
                }
                if (!close)
                {
                    Shoot(wood, base, knee, bark, radius * .51f);
                    continue;
                }
                Limb(wood, base, knee, position, side, bark, radius * (leader ? .41f : .57f), .021f, 5);
                for (int fork = 0; fork < (j < 3 ? 2 : 1); ++fork)
                {
                    const float sign = fork ? 1.f : -1.f;
                    const float extent = width * sign * random.Roll(.35f, .71f);
                    const V branch = position + side * extent - Up * (h * random.Roll(.018f, .125f));
                    const V elbow = knee + (branch - knee) * .58f + axis * (r * .14f);
                    Limb(wood, knee, elbow, branch, side, bark, radius * .24f, .014f, 3);
                    const float length = random.Roll(.31f, .58f);
                    const V twig = axis * length + side * (.21f * sign) - Up * random.Roll(.06f, .34f);
                    Shoot(wood, branch, branch + twig, bark, .019f);
                    Spray(meshes.leaves, random, branch, twig, color, 4);
                    const V tip = branch + axis * (.39f * width) + twig;
                    Bough(meshes.fronds, random, elbow, tip - elbow, width, color);
                    if (j < 2)
                    {
                        // Break the low silhouette with a second leaf-bearing
                        // shoot hanging out of the plane of the folded spray.
                        const auto lateral = axis * .24f + side * (sign * .36f) - Up * .32f;
                        Shoot(wood, elbow, elbow + lateral, bark, .017f);
                        Spray(meshes.leaves, random, elbow, lateral, color, 4);
                    }
                }
            }

            // Epicormic shoots let the player see leaves below the crown.
            if (close)
            {
                Dice d{Mix(key + 3721)};
                const int shoots = 1 + int(d.Roll() * 3);
                for (int i = 0; i < shoots; ++i)
                {
                    const auto axis = Axis(turn + i * 2.4f);
                    const auto side = NGIN::Math::Cross(Up, axis);
                    const auto p = center(d.Roll(.12f, .29f));
                    const float length = d.Roll(.57f, 1.11f);
                    const auto q = p + axis * length + Up * d.Roll(.08f, .51f);
                    const V elbow = p + (q - p) * .51f + side * d.Roll(-.18f, .18f);
                    Limb(wood, p, elbow, q, side, bark, radius * .24f, .016f, 4);
                    for (int j = 0; j < 3; ++j)
                    {
                        const V twig = axis * .31f + side * (.27f * (j - 1)) + Up * d.Roll(-.19f, .24f);
                        const auto base = j == 1 ? elbow : q;
                        Shoot(wood, base, base + twig, bark, .019f);
                        Spray(meshes.leaves, d, base, twig, tint, 6);
                    }
                }
            }
        }

        // Curved crown groups, oblique silhouette pairs and occupied crown
        // voxels all start with the same envelope of source trees.
        struct Envelope
        {
            float left{}, right{}, nearZ{}, farZ{}, bottom{}, top{};
            V tint{}, lean{};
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
                lean = lean + tree.lean;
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

        void Proxy(Model& m, const Envelope& group, CrownMode mode, float step)
        {
            // Sink roots slightly into the coarse terrain interpolation.
            const float bottom = group.bottom - .12f * step;
            const V at{(group.left + group.right) * .5f, bottom, (group.nearZ + group.farZ) * .5f};
            const auto h = group.top - bottom, rx = (group.right - group.left) * .5f,
                       rz = (group.farZ - group.nearZ) * .5f;
            const auto r = (rx + rz) * .5f;
            const auto color = group.tint * (1.f / group.count);
            const auto lean = group.lean * (1.f / group.count);
            Dice random{Mix(group.key)};
            const auto turn = random.Roll(0, Tau);
            const auto a = Axis(turn), b = NGIN::Math::Cross(Up, a);
            if (mode == CrownMode::Impostor)
            {
                Silhouette(m, at, a, lean + b * (r * .14f), color, r * 1.14f, h * 1.06f);
                Silhouette(m, at, b, lean + a * (r * -.14f), color, r * 1.14f, h * 1.06f);
                Tuft(m, at + lean * .61f + Up * (h * .72f), a, 4.8f, r, r, color);
            }
            else if (mode == CrownMode::Voxel)
            {
                // Three orthogonal cutouts per occupied 3D cell. Use the
                // actual herb layer and treetops for vertical bounds instead
                // of inflating the profile to the voxel grid.
                Silhouette(m, at, V{1, 0, 0}, V{}, color, rx * 1.1f, h);
                Silhouette(m, at, V{0, 0, 1}, V{}, color, rz * 1.1f, h);
                Tuft(m, at + Up * (h * .78f), V{1, 0, 0}, 6, rz, rx, color);
            }
            else
            {
                Silhouette(m, at, a, lean + b * (r * .09f), color, r * 1.03f, h * 1.02f);
                for (int j = 0; j < 3; ++j)
                {
                    const V axis = Axis(turn + j * Tau / 3);
                    const bool upper = j == 2;
                    const V offset =
                        axis * (r * (upper ? .12f : .35f)) + Up * ((upper ? .75f : random.Roll(.53f, .62f)) * h);
                    Tuft(m, at + offset + lean * (upper ? .66f : .32f), axis, upper ? 2.6f : random.Roll(.12f, .58f),
                         r * (upper ? .82f : .95f), upper ? std::min(r, .49f * h) : h * .42f, color);
                }
            }
        }

        void PlantedGeometry(Stand& meshes, const Site& site, const Tile& tile, CrownMode mode, const Landscape* edits)
        {
            const auto tree = Sapling(site, false);
            if (tile.level < 2)
                Mature(meshes, tree, site, tile.level == 0, edits);
            else
            {
                Envelope bounds;
                bounds.Insert(tree);
                Proxy(meshes.crown, bounds, mode, tile.size / 32);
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
                for (int l = 0; l < 9; ++l)
                {
                    const auto axis = Axis(turn + l * 2.399963f);
                    const auto t = .23f + .057f * l;
                    Bough(meshes.fronds, d, root + Up * (h * t), axis * r + Up * (h * .3f), r * 1.65f, tree.tint);
                }
                const auto axis = Axis(turn);
                const auto origin = root + Up * (h * .32f), shoot = axis * (r * .7f) + Up * .25f;
                Stem(meshes.bark, origin, origin + shoot, NGIN::Math::Cross(Up, axis), tree.bark, .031f, .007f, 3);
                Spray(meshes.leaves, d, origin, shoot, tree.tint, 4);
            }
        }
    } // namespace

    auto SampleTree(int i, int j, const Landscape& edits) -> WorldTree
    {
        const auto d = NGIN::Scene::EvaluateSite(edits, i, j);
        if (!d.accepted) return {};
        return PlantedTree({0, d.site.x, d.site.z, d.species, d.scale, d.site.appearance}, edits);
    }

    auto PlantedTree(const NGIN::Scene::TreePlacement& t, const Landscape& edits) -> WorldTree
    {
        const auto plane = GroundAt(t.x, t.z, edits);
        const auto key = t.appearance ? t.appearance : Mix(unsigned(t.id) ^ Mix(unsigned(t.id >> 32) + 0x7ad23f59u));
        const auto biome = t.species == NGIN::Scene::Tree::Spruce ? Biome::Spruce
                           : t.species == NGIN::Scene::Tree::Birch ? Biome::Birch : Biome::Autumn;
        return {t.x, plane.height, t.z, key, biome, t.scale, t.id, plane.slopeX, plane.slopeZ};
    }

    void BuildPlantedTree(const Tile& tile, Geometry& geometry, CrownMode mode, const NGIN::Scene::TreePlacement& tree,
                          const Landscape& edits)
    {
        Stand meshes;
        PlantedGeometry(meshes, Plant(tree, edits), tile, mode, &edits);
        meshes.Append(geometry);
    }

    auto CountStems(const Tile& tile, bool stress, bool chapel, const Landscape* edits) -> unsigned
    {
        const int x0 = int(tile.x) / 4, z0 = int(tile.z) / 4, width = int(tile.size) / 4;
        unsigned total = 0;
        for (int z = 0; z < width; ++z)
            for (int x = 0; x < width; ++x)
                total += stress && !chapel && !edits ? LoadCount(x0 + x, z0 + z)
                                                     : Sample(x0 + x, z0 + z, stress, chapel, edits).count;
        Planted(tile, edits, [&](const Site&) { ++total; });
        return total;
    }

    // One static proxy per occupied planting cell. Preserve the gaps that let
    // indirect light through the fringe, even in the synthetic stress world.
    static void AddProxy(Model* trunks, CanopyGrid& canopy, const Tree& tree)
    {
        const float h = tree.height;
        const auto centre = tree.root + Up * (h * .66f) + tree.lean * .43f;
        if (trunks)
            Stem(*trunks, tree.root, centre, V{1, 0, 0}, V{.115f, .09f, .067f}, .022f * h, .007f * h, 4);

        // Integrate an ellipsoid along Y. Taper the density at its
        // perimeter so the last occupied column casts no hard outline.
        const float r = tree.radius;
        const float cx = centre.X() - canopy.x - .5f, cz = centre.Z() - canopy.z - .5f;
        const int last = int(canopy.side) - 1;
        const float density = tree.species == Species::Spruce ? .41f : tree.species == Species::Alder ? .22f : .31f;
        for (int z = std::max(0, int(std::ceil(cz - r))); z <= std::min(last, int(cz + r)); ++z)
            for (int x = std::max(0, int(std::ceil(cx - r))); x <= std::min(last, int(cx + r)); ++x)
            {
                const float chord = 1 - ((x - cx) * (x - cx) + (z - cz) * (z - cz)) / (r * r);
                if (chord <= 0)
                    continue;
                const float half = .34f * h * std::sqrt(chord);
                auto& column = canopy.columns[z * canopy.side + x];
                const float bottom = centre.Y() - half, top = centre.Y() + half;
                column.bottom = column.opticalDepth > 0 ? std::min(column.bottom, bottom) : bottom;
                column.top = column.opticalDepth > 0 ? std::max(column.top, top) : top;
                column.opticalDepth += density * (2 * half) * chord;
                column.extinction = column.opticalDepth / std::max(.01f, column.top - column.bottom);
            }
    }

    void BuildWorldProxy(const Tile& tile, Model* trunks, CanopyGrid& canopy, std::span<const WorldTree> trees)
    {
        for (const auto& t : trees)
            if (!t.planted) AddProxy(trunks, canopy, Sapling(FromRecord(t), false));
        OrderedPlants(tile, trees, [&](const Site& site) { AddProxy(trunks, canopy, Sapling(site, false)); });
    }

    void BuildCanopyProxy(const Tile& tile, Model* trunks, CanopyGrid& canopy, bool stress, bool chapel,
                          const Landscape* edits)
    {
        const int x0 = int(tile.x) / 4, z0 = int(tile.z) / 4, width = int(tile.size) / 4;
        for (int z = 0; z < width; ++z)
            for (int x = 0; x < width; ++x)
            {
                const auto site = Sample(x0 + x, z0 + z, stress, chapel, edits);
                if (site.count)
                    AddProxy(trunks, canopy, Sapling(site, stress));
            }
        Planted(tile, edits, [&](const Site& site) { AddProxy(trunks, canopy, Sapling(site, false)); });
    }

    template<class ReadSite, class ReadPlanted>
    static auto AssembleCanopy(const Tile& tile, Geometry& geometry, CrownMode mode, bool stress, CanopyStats* stats,
                               const Landscape* edits, ReadSite read, ReadPlanted placed) -> unsigned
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
                        const auto site = read(x0 + x + i, z0 + z + j);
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
                            Mature(meshes, tree, site, tile.level == 0, edits);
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
                    Proxy(meshes.crown, layer.bounds, mode, tile.size / 32);
                    ++counters.proxies;
                }
            }
        placed([&](const Site& site) {
            PlantedGeometry(meshes, site, tile, mode, edits);
            ++total;
            if (tile.level < 2)
                ++counters.individual;
            else
                ++counters.proxies;
        });
        meshes.Append(geometry);
        if (stats)
            *stats = counters;
        return total;
    }

    auto BuildCanopy(const Tile& tile, Geometry& geometry, CrownMode mode, bool stress, CanopyStats* stats, bool chapel,
                     const Landscape* edits) -> unsigned
    {
        return AssembleCanopy(tile, geometry, mode, stress, stats, edits,
                              [&](int i, int j) { return Sample(i, j, stress, chapel, edits); },
                              [&](auto visit) { Planted(tile, edits, visit); });
    }

    auto BuildWorldCanopy(const Tile& tile, Geometry& geometry, CrownMode mode, CanopyStats* stats,
                          std::span<const WorldTree> trees) -> unsigned
    {
        const int x0 = int(tile.x) / 4, z0 = int(tile.z) / 4, width = int(tile.size) / 4;
        std::vector<const WorldTree*> cells(width * width);
        for (const auto& t : trees)
        {
            if (t.planted) continue;
            const int x = NGIN::Scene::HomeCell(t.x) - x0, z = NGIN::Scene::HomeCell(t.z) - z0;
            if (x >= 0 && z >= 0 && x < width && z < width)
                cells[z * width + x] = &t;
        }
        auto read = [&](int i, int j) {
            const auto* t = cells[(j - z0) * width + i - x0];
            return t ? FromRecord(*t) : Site{};
        };
        auto placed = [&](auto visit) { OrderedPlants(tile, trees, visit); };
        return AssembleCanopy(tile, geometry, mode, false, stats, nullptr, read, placed);
    }
} // namespace Meadow

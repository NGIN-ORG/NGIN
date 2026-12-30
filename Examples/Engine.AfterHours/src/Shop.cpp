#include "Shop.hpp"
#include <algorithm>
#include <cmath>
#include <fstream>
#include <map>
#include <stdexcept>
#include <string_view>

namespace AfterHours
{
    namespace
    {
        constexpr float Pi = 3.14159265f;
        struct Point
        {
            Vec p, n;
            float u, v;
        };
        struct Part
        {
            unsigned material;
            std::vector<Point> points;
            std::vector<unsigned> indices;
        };
        struct Asset
        {
            unsigned first;
            std::vector<Part> parts;
        };

        // AHM is an offline product for the two review programs. Never
        // interpret offsets, paths or executable content from the payload.
        auto Read(Shop& shop, std::filesystem::path path) -> Asset
        {
            static_assert(sizeof(Point) == 32 && sizeof(unsigned) == 4);
            std::ifstream in(path, std::ios::binary);
            const auto fail = [&]() { throw std::runtime_error("Missing or corrupt cook: " + path.string()); };
            const auto read = [&](auto* p, std::size_t n = 1) {
                if (!in.read(reinterpret_cast<char*>(p), n * sizeof(*p)))
                    fail();
            };
            unsigned magic, materials, parts;
            read(&magic);
            read(&materials);
            read(&parts);
            if (magic != 0x314d4841 || !materials || materials > 128 || parts > 2048)
                fail();
            Asset asset{unsigned(shop.materials.size())};
            char label[96];
            for (unsigned i = 0; i < materials; ++i)
            {
                auto& m = shop.materials.emplace_back();
                read(label, 96);
                const std::string_view material(label, std::find(label, label + sizeof(label), '\0'));
                read(&m.width);
                read(&m.height);
                if (!m.width || !m.height || m.width > 4096 || m.height > 4096)
                    fail();
                for (auto& pixels : m.maps)
                {
                    pixels.resize(m.width * m.height * 4);
                    read(pixels.data(), pixels.size());
                }
                // These two opaque glTF diffusers enclose the actual filament.
                // Give the cover a fraction of its fixture's emission in the
                // raster and ray materials. The live circuit still owns power.
                if (material == "hanging_industrial_lamp_glass" || material == "industrial_wall_lamp_glass")
                {
                    auto& arm = m.maps[2];
                    for (std::size_t k = 3; k < arm.size(); k += 4)
                        arm[k] = std::max(arm[k], static_cast<unsigned char>(42));
                }
            }
            for (unsigned i = 0; i < parts; ++i)
            {
                auto& p = asset.parts.emplace_back();
                unsigned count, indices;
                read(label, 96);
                read(&p.material);
                read(&count);
                read(&indices);
                if (p.material >= materials || !count || !indices || count > 2000000 || indices > 6000000 ||
                    indices % 3)
                    fail();
                p.material += asset.first;
                p.points.resize(count);
                p.indices.resize(indices);
                read(p.points.data(), count);
                read(p.indices.data(), indices);
                const auto bounded = [](float v) { return std::abs(v) <= 1e6f; };
                for (const auto& v : p.points)
                    if (!std::ranges::all_of(v.p, bounded) || !std::ranges::all_of(v.n, bounded) ||
                        !bounded(v.u) || !bounded(v.v))
                        fail();
                for (auto index : p.indices)
                    if (index >= count)
                        fail();
            }
            if (in.peek() != std::char_traits<char>::eof())
                fail();
            return asset;
        }

        auto Unit(Vec p) -> Vec
        {
            const float length = std::max(1e-8f, std::sqrt(p[0] * p[0] + p[1] * p[1] + p[2] * p[2]));
            for (float& x : p)
                x /= length;
            return p;
        }

        struct Workshop
        {
            Shop& shop;
            std::filesystem::path directory;
            bool needsRays;
            std::map<std::string, Asset> assets;
            std::map<unsigned, std::vector<unsigned>> groups;
            std::vector<Vec> moving, cartCasters;
            std::vector<Hit> cartHits;

            auto Load(const std::string& id) -> const Asset&
            {
                auto [it, inserted] = assets.try_emplace(id);
                const bool sign = id == "relay" || id == "service" || id == "open";
                if (inserted)
                    it->second = Read(shop, directory / (sign ? "signs" : "assets") / (id + ".ahm"));
                return it->second;
            }

            // Carry a diffuse sample per primitive into the room's ray
            // representation. Small reflectors use the authored UVs as well.
            void Add(unsigned mat, std::span<const unsigned> indices, unsigned base, Vec center)
            {
                const auto& vertices = shop.vertices;
                const Row tag = vertices[base].tags;
                if (tag[0] == 2)
                {
                    shop.glass.push_back({unsigned(shop.indices.size()), unsigned(indices.size()), mat, center});
                    for (auto i : indices)
                        shop.indices.push_back(base + i);
                    return;
                }
                auto& group = groups[mat];
                const auto& m = shop.materials[mat];
                for (auto i : indices)
                {
                    group.push_back(base + i);
                    if (tag[3] < 0)
                    {
                        const Vec p = vertices[base + i].position;
                        if (!tag[1])
                            cartCasters.push_back(p);
                        if (needsRays)
                            shop.cartTriangles.push_back(p);
                        continue;
                    }
                    if (tag[3])
                    {
                        const auto& position = vertices[base + i].position;
                        if (vertices[base + i].tags[3] == 2)
                            shop.casters.push_back(position);
                        else
                            moving.push_back(position);
                    }
                    else
                    {
                        if (!tag[1])
                            shop.casters.push_back(vertices[base + i].position);
                        if (needsRays)
                            shop.triangles.push_back(vertices[base + i].position);
                    }
                }
                if (!needsRays || tag[3] > 0)
                    return; // the moving curtain is intersected analytically
                for (unsigned i = 0; i < indices.size(); i += 3)
                {
                    const auto& a = vertices[base + indices[i]];
                    const auto& b = vertices[base + indices[i + 1]];
                    const auto& c = vertices[base + indices[i + 2]];
                    Vec n{};
                    for (int j = 0; j < 3; ++j)
                        n[j] = a.normal[j] + b.normal[j] + c.normal[j];
                    n = Unit(n);
                    const auto texel = [](float uv, unsigned size) {
                        uv /= 3;
                        return std::min(size - 1, unsigned((uv - std::floor(uv)) * size));
                    };
                    const unsigned offset =
                        4 * (texel(a.u + b.u + c.u, m.width) + texel(a.v + b.v + c.v, m.height) * m.width);
                    const auto color = [&](int j) {
                        return std::pow(m.maps[0][offset + j] / 255.f, 2.2f) * (1 - m.maps[2][offset + 2] / 255.f);
                    };
                    (tag[3] < 0 ? cartHits : shop.hits)
                        .push_back({{n[0], n[1], n[2], tag[1]},
                                    {color(0), color(1), color(2), tag[2] * m.maps[2][offset + 3] / 255.f}});
                }
            }

            struct Placement
            {
                float yaw{}, scale{1}, width{1}, pitch{};
                unsigned first{}, count{}, light{};
                float gain{}, shutter{};
            };
            // Dimensions and orientation come from the source mesh. Placement
            // uses the centre of its footprint, at its lowest contact.
            void Place(const char* id, float x, float y, float z, Placement p)
            {
                const auto& data = Load(id);
                if (p.first >= data.parts.size() || p.count > data.parts.size() - p.first)
                    throw std::runtime_error(std::string("Missing part in ") + id);
                auto parts = std::span(data.parts).subspan(p.first);
                if (p.count)
                    parts = parts.first(p.count);
                Vec lo{1e6f, 1e6f, 1e6f}, hi{-1e6f, -1e6f, -1e6f};
                const float s = std::sin(p.yaw * Pi / 180), c = std::cos(p.yaw * Pi / 180);
                const float a = std::sin(p.pitch * Pi / 180), b = std::cos(p.pitch * Pi / 180);
                const auto turn = [&](Vec v, float width) -> Vec {
                    const float t = a * v[1] + b * v[2];
                    return {c * v[0] * width + s * t, b * v[1] - a * v[2], c * t - s * v[0] * width};
                };
                for (auto& part : parts)
                    for (auto& vertex : part.points)
                    {
                        Vec q = turn(vertex.p, p.width);
                        for (int i = 0; i < 3; i++)
                        {
                            lo[i] = std::min(lo[i], q[i]);
                            hi[i] = std::max(hi[i], q[i]);
                        }
                    }
                for (auto& part : parts)
                {
                    unsigned start = unsigned(shop.vertices.size());
                    for (auto& v : part.points)
                    {
                        auto q = turn(v.p, p.width);
                        q = {x + p.scale * (q[0] - (lo[0] + hi[0]) * .5f), y + p.scale * (q[1] - lo[1]),
                             z + p.scale * (q[2] - (lo[2] + hi[2]) * .5f)};
                        shop.vertices.push_back(
                            {q, Unit(turn(v.n, 1 / p.width)), v.u, v.v, {0, float(p.light), p.gain, p.shutter}});
                    }
                    if (p.shutter > 0)
                    {
                        // Split headbox and rails from the wide horizontal
                        // slats using their authored, unscaled dimensions.
                        std::vector<unsigned> split;
                        for (unsigned i = 0; i < part.indices.size(); i += 3)
                        {
                            const auto& a = part.points[part.indices[i]].p;
                            const auto& b = part.points[part.indices[i + 1]].p;
                            const auto& c = part.points[part.indices[i + 2]].p;
                            bool fixed = std::max({a[1], b[1], c[1]}) > 2.09f || std::min({a[0], b[0], c[0]}) > .48f ||
                                         std::max({a[0], b[0], c[0]}) < -.48f;
                            for (int j = 0; j < 3; j++)
                            {
                                auto v = shop.vertices[start + part.indices[i + j]];
                                v.tags[3] = fixed ? 2 : 1;
                                split.push_back(unsigned(shop.vertices.size()) - start);
                                shop.vertices.push_back(v);
                            }
                        }
                        Add(part.material, split, start, {x, y, z});
                        continue;
                    }
                    Add(part.material, part.indices, start, {x, y, z});
                }
            }

            // Architecture uses metre-calibrated scans with continuous UVs.
            void Panel(const char* id, float repeat, Vec lo, Vec hi, float surface = 0)
            {
                unsigned d = lo[0] == hi[0] ? 0 : lo[1] == hi[1] ? 1 : 2;
                unsigned u = d == 0 ? 2 : 0, v = d == 1 ? 2 : 1;
                Vec normal{};
                normal[d] = 1;
                const unsigned base = unsigned(shop.vertices.size());
                for (unsigned i = 0; i < 4; ++i)
                {
                    Vec p = lo;
                    if (i & 1)
                        p[u] = hi[u];
                    if (i & 2)
                        p[v] = hi[v];
                    shop.vertices.push_back({p, normal, p[u] / repeat, -p[v] / repeat, {surface}});
                }
                Add(Load(id).first, std::array{0u, 1u, 2u, 2u, 1u, 3u}, base,
                    {(lo[0] + hi[0]) * .5f, (lo[1] + hi[1]) * .5f, (lo[2] + hi[2]) * .5f});
            }
            void Build(bool weldingRig);
            void Lab(bool neutral);
        };
        // Open-front colour-bleeding control. Dimensions, albedo and emitter
        // match tools/Cycles.py. It uses the same material, shadow and probe
        // paths as the shop, including the independent translating mesh.
        void Workshop::Lab(bool neutral)
        {
            const auto swatch = [&](const char* name, unsigned char r, unsigned char g, unsigned char b,
                                    unsigned char rough = 209, unsigned char metal = 0) {
                unsigned id = unsigned(shop.materials.size());
                Material m{1, 1};
                m.maps[0] = {r, g, b, 255};
                m.maps[1] = {128, 128, 255, 255};
                m.maps[2] = {255, rough, metal, 0};
                shop.materials.push_back(std::move(m));
                assets.emplace(name, Asset{id});
                return id;
            };
            swatch("white", 214, 214, 214);
            swatch("red", 181, 47, 37);
            swatch("green", 47, 157, 72);
            Panel("white", 1, {-2, 0, -2}, {2, 0, 2});
            Panel("white", 1, {-2, 3.5f, -2}, {2, 3.5f, 2});
            Panel("white", 1, {-2, 0, -2}, {2, 3.5f, -2});
            Panel("red", 1, {-2, 0, -2}, {-2, 3.5f, 2});
            Panel("green", 1, {2, 0, -2}, {2, 3.5f, 2});
            const auto sphere = [&](Vec center, float radius, unsigned material, bool movable) {
                constexpr unsigned slices = 96, rows = slices / 2;
                std::vector<unsigned> indices;
                const unsigned base = unsigned(shop.vertices.size());
                for (unsigned y = 0; y <= rows; ++y)
                {
                    float v = float(y) / rows;
                    float a = Pi * v;
                    for (unsigned x = 0; x < slices; ++x)
                    {
                        float u = float(x) / slices;
                        float b = 2 * Pi * u;
                        Vec n{std::sin(a) * std::cos(b), std::cos(a), std::sin(a) * std::sin(b)};
                        Vec p = center;
                        for (int i = 0; i < 3; ++i)
                            p[i] += radius * n[i];
                        shop.vertices.push_back({p, n, u, v, {0, 0, 0, movable ? -1.f : 0.f}});
                        if (y == rows)
                            continue;
                        const unsigned k = y * slices + x, l = y * slices + (x + 1) % slices;
                        if (y)
                            indices.insert(indices.end(), {k, l, k + slices});
                        if (y + 1 < rows)
                            indices.insert(indices.end(), {l, l + slices, k + slices});
                    }
                }
                Add(material, indices, base, center);
            };
            sphere({-.52f, .62f, .48f}, .62f, swatch("ball", 220, neutral ? 220 : 32, neutral ? 220 : 28), true);
            sphere({.88f, .55f, -.56f}, .55f, swatch("polished", 200, 200, 200, 41, 255), false);
            sphere({-1.11f, .40f, -1.05f}, .40f, swatch("rough", 200, 200, 200, 161, 255), false);
        }

        void Workshop::Build(bool weldingRig)
        {
            constexpr auto brick = "factory_brick", concrete = "dirty_concrete", iron = "rusty_painted_metal";
            constexpr auto pipe = "modular_industrial_pipes_01", wires = "modular_electric_cables";
            constexpr auto strip = "mounted_fluorescent_lights", rack = "steel_frame_shelves_01";
            constexpr auto box = "cardboard_box_01", can = "metal_jerrycan", radio = "vintage_radio_transceiver";
            constexpr auto spray = "lubricant_spray", desk = "metal_office_desk";
            Panel("concrete_floor_worn_001", 3, {-4.5f, 0, -7}, {9, 0, 4.8f}, 1);
            Panel(concrete, 3, {-4.5f, 3.65f, -7}, {4.5f, 3.65f, 4.8f});
            Panel(brick, 1.5f, {-4.5f, 0, -7}, {4.5f, 3.65f, -7});
            Panel(brick, 1.5f, {-4.5f, 0, -7}, {-4.5f, 3.65f, 4.8f});
            Panel(brick, 1.5f, {-4.5f, 0, 4.8f}, {4.5f, 3.65f, 4.8f});
            Panel(brick, 1.5f, {-4.5f, 0, -3.45f}, {1.4f, 3.65f, -3.45f});
            Panel(brick, 1.5f, {3.4f, 0, -3.45f}, {4.5f, 3.65f, -3.45f});
            Panel(brick, 1.5f, {1.4f, 2.38f, -3.45f}, {3.4f, 3.65f, -3.45f});
            Place("rollershutter_door", 2.4f, -.005f, -3.292f, {.scale = 1.01f, .width = 2, .count = 1, .shutter = 1});
            Panel("metal_plate", .5f, {1.3f, .003f, -3.78f}, {3.5f, .003f, -3.05f}, 1);
            Panel("rubber_tiles", 2, {-3.1f, .004f, -3.44f}, {.79f, .004f, -.93f});

            // Opaque backing between the tracks. The source shutter has
            // narrow manufacturing gaps below the shadow map's texel size.
            moving.insert(moving.end(), {{1.37f, -.01f, -3.46f},
                                         {3.43f, -.01f, -3.46f},
                                         {1.37f, 2.4f, -3.46f},
                                         {1.37f, 2.4f, -3.46f},
                                         {3.43f, -.01f, -3.46f},
                                         {3.43f, 2.4f, -3.46f}});
            // The bay looks across a service lane. A partly lowered shutter
            // and two rain-streaked sheets share the same sight line.
            Panel(brick, 1.5f, {4.5f, 0, -7}, {4.5f, 3.65f, -1.7f});
            Panel(brick, 1.5f, {4.5f, 0, 2.6f}, {4.5f, 3.65f, 4.8f});
            Panel(concrete, 3, {4.5f, 0, -1.7f}, {4.5f, .58f, 2.6f});
            Panel(iron, 2.2f, {4.5f, 2.95f, -1.7f}, {4.5f, 3.65f, 2.6f});
            Panel("rain_glass", 1.3f, {4.51f, .57f, -1.7f}, {4.51f, 2.96f, 2.6f}, 2);
            Panel("rain_glass", 2.2f, {4.42f, .57f, -1.7f}, {4.42f, 2.96f, 2.6f}, 2);
            Panel(iron, 2.2f, {4.19f, .58f, -1.76f}, {4.65f, .58f, 2.68f});
            for (float z : {-1.7f, -.27f, 1.16f, 2.59f})
                Panel(iron, 2.2f, {4.4f, .55f, z - .035f}, {4.4f, 3.1f, z + .035f});
            Place("rollershutter_door", 4.74f, 2.36f, .42f, {.yaw = -90, .width = 4, .first = 1, .count = 1});
            for (int i = -1; i <= 1; i++)
                for (int j = 0; j < 2; j++)
                    Place("modular_factory_facade", 8.65f, j * 3.f, i * 3.f + .5f,
                          {.yaw = -90, .first = j ? 152u : 140u, .count = 1});
            Place("open", 8.54f, 1.55f, .5f, {.yaw = -90, .scale = 1.45f, .light = 8, .gain = 2});
            Place("industrial_wall_lamp", 8.49f, 2.2f, 2.3f, {.yaw = -90, .light = 9, .gain = 4});
            Place("metal_trash_can", 8.08f, 0, -.55f, {.yaw = -123, .count = 4});
            Place("metal_trash_can", 7.91f, 0, -1.38f, {.yaw = -67, .first = 4});

            // Enamel sign, aged conduit, power distribution and service bell.
            Place("relay", -1.02f, 2.09f, -3.37f, {.scale = 2.63f, .light = 1, .gain = 4});
            Place("service", -1.02f, 1.78f, -3.36f, {.scale = 2.37f, .light = 2, .gain = 2.4f});
            Place("vintage_telephone_wall_clock", .89f, 1.92f, -3.34f, {});
            Place("power_box_01", -2.8f, 1.58f, -3.23f, {});
            Place("fire_alarm", 3.77f, 1.46f, -3.4f, {});
            Place("korean_fire_extinguisher_01", 3.8f, .3f, -3.23f, {});
            Place("utility_box_01", -4.26f, 1.18f, .61f, {90});
            for (float x : {-2.85f, -2.73f, 3.92f})
            {
                Place(wires, x, 2.05f, -3.42f, {.scale = 1.27f, .first = 22, .count = 1});
                Place(wires, x, 2.82f, -3.42f, {.scale = 1.27f, .first = 22, .count = 1});
            }
            Place(wires, 1.18f, 1.02f, -3.39f, {.first = 48, .count = 1});
            for (float y : {3.16f, 3.42f})
                for (int i = 0; i < 5; i++)
                    Place(pipe, -3.99f + 1.955f * i, y, -3.27f, {.yaw = 90, .pitch = 90, .first = 1, .count = 1});
            for (int i = 0; i < 4; i++)
                Place(pipe, -4.28f, 2.97f, -2.41f + 1.955f * i, {.pitch = 90, .first = 1, .count = 1});
            Place(strip, 2.41f, 2.59f, -3.36f, {.scale = 1.38f, .pitch = -90, .count = 2, .light = 3, .gain = 16});
            Place("hanging_industrial_lamp", -1.66f, 2.295f, .64f, {.light = 6, .gain = 1.5f});
            Place("industrial_caged_sconce", -4.39f, 1.88f, 1.94f, {.yaw = 90, .count = 1, .light = 7, .gain = 5});
            Place(strip, 3.85f, 3.6f, .37f, {.yaw = 90, .scale = 1.4f, .count = 2, .light = 10, .gain = 3});

            // Main repair bench. The hand lamp points inward over an open PCB.
            constexpr float top = .792f;
            Place(desk, -1.99f, .004f, -2.86f, {});
            Place(desk, .017f, .004f, -2.86f, {});
            Place(radio, -1.98f, top, -3.02f, {9});
            Place("retro_multimeter", -1.53f, top, -2.77f, {-18});
            Place("circuit_board", -1.963f, top, -2.613f, {-6, .755f});
            Place("desk_lamp_arm_01", -2.69f, .704f, -3.32f, {.yaw = -118, .light = 4, .gain = 6});
            Place("pliers", -2.41f, top, -2.59f, {.yaw = -36, .pitch = 90});
            Place("flathead_screwdriver", -1.65f, top, -2.55f, {.yaw = 19, .pitch = 90});
            Place("bench_vice_01", -2.79f, top, -2.51f, {9});
            if (weldingRig)
            {
                // Assemble a suspended feed and electrode from the workshop's
                // existing scanned pipe fittings. Angled sections share an axis.
                const auto tube = [&](float offset, float scale, unsigned part) {
                    const float length = scale * (part == 0 ? .859f : 1.955f);
                    Place(pipe, -2.773f - (offset + length * .5f) * .6f,
                          1.085f + offset * .8f - .062f * scale, -2.418f,
                          {.yaw = -90, .scale = scale, .pitch = 36.87f, .first = part, .count = 1});
                };
                tube(.002f, .024f, 1);
                tube(.039f, .117f, 0);
                tube(.128f, .214f, 1);
                tube(.533f, .29f, 0);
                Place(pipe, -3.237f, 1.65f, -2.418f, {.scale = .47f, .first = 6, .count = 1});
                Place(pipe, -3.237f, 1.78f, -2.418f, {.scale = .42f, .first = 1, .count = 1});
                Place(pipe, -3.237f, 2.583f, -2.418f, {.scale = .42f, .first = 1, .count = 1});
                Place(pipe, -3.237f, 3.386f, -2.418f, {.scale = .42f, .first = 0, .count = 1});
            }
            Place("industrial_microscope", -.58f, top, -2.94f, {38});
            Place("metal_tool_chest", .41f, top, -3.06f, {-7});
            Place(spray, -.16f, top, -2.82f, {15});
            Place(spray, -.26f, top, -2.76f, {-35, .83f});
            Place("metal_stool_01", -1.68f, .004f, -1.91f, {12, .9f});
            Place("metal_stool_01", .09f, .004f, -2.04f, {-15, .9f});
            Place("metal_toolbox", .05f, .004f, -2.67f, {12});
            Place(box, -2, .004f, -2.65f, {16, .81f});

            const auto stock = [&](float x, float z, float yaw) {
                Place(rack, x, 0, z, {yaw, .1f});
                Place("industrial_pastic_container", x, .115f, z, {yaw + 86, .93f});
                Place("boombox", x, .622f, z, {yaw - 4});
                Place("metal_toolbox", x, 1.13f, z, {yaw + 9});
                Place(box, x, 1.635f, z, {yaw - 89, .92f});
                Place(can, x, 2.141f, z, {yaw - 18});
            };
            stock(-3.71f, -3.04f, 0);
            Place(rack, -4.11f, 0, -2.04f, {90, .1f});
            Place(box, -4.1f, .115f, -2.23f, {91, .82f});
            Place(can, -4.12f, .115f, -1.79f, {99, .86f});
            Place("metal_toolbox", -4.1f, .622f, -2.25f, {105});
            Place(spray, -3.93f, .622f, -1.75f, {90});
            Place(spray, -3.93f, .622f, -1.86f, {50});
            Place("industrial_pastic_container", -4.11f, 1.128f, -1.96f, {.yaw = 9, .scale = .87f});
            Place("boombox", -4.12f, 1.635f, -2.01f, {85});
            Place(box, -4.11f, 2.141f, -2.28f, {95, .9f});
            stock(-4.12f, 3.29f, 90);
            stock(3.83f, -6.6f, 0);
            Place("tool_cart", -3.63f, 0, -.66f, {73});
            Place("metal_toolbox", -3.63f, .865f, -.7f, {71});
            Place("metal_jerrycan", -3.65f, .208f, -.91f, {68});
            Place(box, -3.53f, .208f, -.39f, {-12, .76f});
            Place(spray, -3.51f, .869f, -.32f, {110});
            Place("retro_multimeter", -3.6f, .87f, -1.04f, {90, .83f});
            Place("pliers", .45f, top, -2.6f, {.yaw = 48, .pitch = 90});
            Place("flathead_screwdriver", .2f, top, -2.6f, {.yaw = 62, .pitch = 90});
            Place("circuit_board", -.5f, top, -2.58f, {12, .63f});
            Place(wires, -2.48f, 1.03f, -3.42f, {.first = 48, .count = 1});
            Place(wires, .38f, 1.18f, -3.42f, {.first = 48, .count = 1});
            Place("metal_trash_can", -3.9f, 0, 1.83f, {.yaw = 78, .first = 4});
            Place("worn_metal_rack", 4.09f, 0, -2.27f, {-90});
            Place(box, 4.12f, .422f, -2.29f, {7});
            Place("portable_generator", 4.08f, .923f, -2.27f, {-90, .78f});
            Place("metal_toolbox", 4.1f, 1.41f, -2.23f, {-93});
            Place("tool_cart", 3.42f, 0, 1.79f, {-103});
            Place("boombox", 3.44f, .866f, 1.84f, {-109});
            Place(desk, 1.97f, 0, 4.22f, {180});
            Place(radio, 1.54f, .788f, 4.2f, {160});
            Place("metal_tool_chest", 2.45f, .788f, 4.26f, {186});
            Place("metal_stool_01", 2.08f, 0, 3.34f, {-20});
            stock(-3.46f, 4.37f, 180);
            stock(-1.16f, 4.37f, 180);
            Place("worn_metal_rack", -2.31f, 0, 4.39f, {180});
            Place(box, -2.28f, .42f, 4.41f, {66, .89f});
            Place("metal_tool_chest", -2.36f, 1.41f, 4.42f, {182});
            Place("metal_toolbox", -2.3f, .92f, 4.45f, {152});
            Place("industrial_wall_lamp", .12f, 2.19f, 4.71f, {.yaw = 180, .light = 11, .gain = 4});
            stock(-3.71f, -6.58f, 0);
            stock(-.23f, -6.58f, 0);
            Place(box, -2.15f, 0, -6.1f, {20, 1.8f});
            Place(box, -1.11f, 0, -6.25f, {-16, 1.2f});
            Place(box, -2.05f, .616f, -6.06f, {12});
            Place("portable_generator", .92f, 0, -5.99f, {21});
            Place("metal_jerrycan", 1.51f, 0, -6.07f, {-16});
            // The inspection lamp rides on a second cart, translated by light 5.
            Place("tool_cart", 2.19f, 0, -5.71f, {.shutter = -1});
            Place("industrial_caged_sconce", 2.19f, .866f, -5.48f, {.count = 1, .light = 5, .gain = 2, .shutter = -1});
            Place("metal_toolbox", 1.82f, .866f, -5.74f, {.yaw = 9, .shutter = -1});
            Place(strip, -3.72f, 2.53f, -1.29f, {.yaw = 90, .count = 2, .light = 15, .gain = 4});
            for (float z : {-1.65f, -.93f})
                for (int i = 0; i < 2; i++)
                    Place(wires, -3.72f, 2.55f + i * .55f, z, {.scale = .91f, .first = 4, .count = 1});
            Place("tool_cart", .23f, 0, -4.68f, {-21});
            Place("metal_toolbox", .29f, .866f, -4.72f, {-28});
        }
    } // namespace

    Shop::Shop(const std::filesystem::path& directory, Settings settings)
    {
        Workshop workshop{*this, directory, settings.NeedsRays()};
        if (settings.lab)
            workshop.Lab(settings.neutralBall);
        else
            workshop.Build(settings.weldingRig);
        hits.insert(hits.end(), workshop.cartHits.begin(), workshop.cartHits.end());
        shutterStart = unsigned(casters.size());
        casters.insert(casters.end(), workshop.moving.begin(), workshop.moving.end());
        cartStart = unsigned(casters.size());
        casters.insert(casters.end(), workshop.cartCasters.begin(), workshop.cartCasters.end());
        for (auto& [mat, group] : workshop.groups)
        {
            opaque.push_back({unsigned(indices.size()), unsigned(group.size()), mat});
            indices.insert(indices.end(), group.begin(), group.end());
        }
    }
} // namespace AfterHours

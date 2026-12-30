#include "Shop.hpp"
#include <NGIN/Serialization/JSON/JsonParser.hpp>
#include <bit>
#include <functional>
#include <limits>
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

        namespace Math = NGIN::Math;
        namespace JSON = NGIN::Serialization::JSON;
        using Objects = std::span<const NGIN::Scene::Object>;

        struct Placement
        {
            std::string asset;
            std::array<float, 5> panel{}; // Normal axis, UV at low and high corners.
            Vec pivot{};
            unsigned first{}, count{}, light{}, surface{};
            float gain{};
            bool isPanel{}, sphere{}, mobile{}, divider{};
        };

        // This is private scene metadata, preserved by NGIN.Scene alongside
        // the editable name, parent and transform. An asset is a single cook
        // identifier, never a path obtained from the scene.
        auto Decode(std::string_view text, std::uint64_t id) -> Placement
        {
            Placement p;
            const auto invalid = [&] {
                throw std::runtime_error("Invalid shop placement on object " + std::to_string(id));
            };
            const auto json = JSON::Parse(text);
            if (!json || !json->Root().IsObject())
                invalid();
            const auto fields = *json->Root().TryObject();
            for (const auto member : fields)
            {
                const auto key = member.Key();
                const auto value = member.Value();
                if (key == "asset")
                    p.asset = value.TryString().value_or(std::string_view{});
                else if (key == "panel" || key == "pivot")
                {
                    p.isPanel |= key == "panel";
                    const auto array = value.TryArray();
                    auto out = key == "panel" ? std::span<float>(p.panel) : std::span<float>(p.pivot);
                    if (!array || array->Size() != out.size())
                        invalid();
                    for (unsigned i = 0; i < out.size(); ++i)
                    {
                        const auto n = (*array)[i].TryDouble();
                        if (!n || !(std::abs(*n) <= 1e6))
                            invalid();
                        out[i] = float(*n);
                    }
                }
                else if (key == "sphere" || key == "mobile" || key == "divider")
                {
                    const auto flag = value.TryBool();
                    if (!flag)
                        invalid();
                    (key == "sphere" ? p.sphere : key == "mobile" ? p.mobile : p.divider) = *flag;
                }
                else if (key == "gain")
                {
                    const auto gain = value.TryDouble();
                    if (!gain || !(*gain >= 0 && *gain <= 65504))
                        invalid();
                    p.gain = float(*gain);
                }
                else
                {
                    const auto n = value.TryUInt64();
                    if (!n || *n > 65535)
                        invalid();
                    if (key == "first") p.first = unsigned(*n);
                    else if (key == "count") p.count = unsigned(*n);
                    else if (key == "light" && *n < 16) p.light = unsigned(*n);
                    else if (key == "surface" && *n <= 2) p.surface = unsigned(*n);
                    else invalid();
                }
            }
            if (p.asset.empty() || p.asset.size() > 96 ||
                p.asset.find_first_not_of("abcdefghijklmnopqrstuvwxyz_0123456789") != std::string::npos ||
                (p.isPanel && (p.sphere || p.mobile || (p.panel[0] != 0 && p.panel[0] != 1 && p.panel[0] != 2))) ||
                (p.divider && !p.isPanel))
                invalid();
            return p;
        }

        // Scene transforms use double precision. Only narrow to the GPU
        // format after composing the hierarchy and transforming a vertex.
        struct Pose
        {
            Math::AffineMatrix3D world;
            Math::Matrix3D normal;

            explicit Pose(Math::AffineMatrix3D matrix) : world(matrix)
            {
                const auto inverse = Math::TryInverse(matrix.Linear());
                if (!inverse)
                    throw std::runtime_error("Singular shop object transform");
                normal = Math::Transpose(*inverse);
            }

            auto Position(Vec p, Vec pivot = {}) const -> Vec
            {
                const auto v = Math::TransformPoint(
                    world, Math::Vector3D{double(p[0]) - pivot[0], double(p[1]) - pivot[1], double(p[2]) - pivot[2]});
                if (!(std::abs(v.X()) <= 1e6 && std::abs(v.Y()) <= 1e6 && std::abs(v.Z()) <= 1e6))
                    throw std::runtime_error("Shop vertex outside supported world bounds");
                return {float(v.X()), float(v.Y()), float(v.Z())};
            }

            auto Normal(Vec n) const -> Vec
            {
                const auto v = normal * Math::Vector3D{n[0], n[1], n[2]};
                return Unit({float(v.X()), float(v.Y()), float(v.Z())});
            }
        };

        // Recreate editor selection only at the same boundaries as uploads.
        // The shutter has a fixed frame and independently moving slats.
        void AddPicking(ShopPicker& picker, std::uint64_t id, const Shop& shop, unsigned base,
                        std::span<const unsigned> indices)
        {
            for (unsigned i = 0; i < indices.size(); i += 3)
            {
                const auto& a = shop.vertices[base + indices[i]];
                const float motion = a.tags[3];
                if (picker.ranges.empty() || picker.ranges.back().object != id || picker.ranges.back().motion != motion)
                    picker.ranges.push_back({id, unsigned(picker.triangles.size()), 0, motion, a.position, a.position});
                auto& range = picker.ranges.back();
                for (auto index : indices.subspan(i, 3))
                {
                    const auto& p = shop.vertices[base + index].position;
                    picker.triangles.push_back(p);
                    for (unsigned j = 0; j < 3; ++j)
                    {
                        range.low[j] = std::min(range.low[j], p[j]);
                        range.high[j] = std::max(range.high[j], p[j]);
                    }
                }
                range.count += 3;
            }
        }

        struct Workshop
        {
            Shop& shop;
            std::filesystem::path directory;
            bool needsRays;
            ShopPicker* picker{};
            std::uint64_t object{};
            std::vector<Math::AffineMatrix3D> divider;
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
                if (picker)
                    AddPicking(*picker, object, shop, base, indices);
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

            void Place(const Placement& p, const Pose& pose)
            {
                const auto& data = Load(p.asset);
                if (p.first >= data.parts.size() || p.count > data.parts.size() - p.first)
                    throw std::runtime_error("Missing part in " + p.asset);
                auto parts = std::span(data.parts).subspan(p.first);
                if (p.count)
                    parts = parts.first(p.count);
                const auto center = pose.Position({});
                const bool shutter = object == 9001;
                const Row tag{0, float(p.light), p.gain, shutter ? 1.f : p.mobile ? -1.f : 0.f};
                for (const auto& part : parts)
                {
                    const unsigned start = unsigned(shop.vertices.size());
                    for (const auto& v : part.points)
                        shop.vertices.push_back({pose.Position(v.p, p.pivot), pose.Normal(v.n), v.u, v.v, tag});
                    if (shutter)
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
                        Add(part.material, split, start, center);
                        continue;
                    }
                    Add(part.material, part.indices, start, center);
                }
                if (shutter)
                {
                    // Fill sub-texel gaps behind the slats in the shadow pass.
                    for (const auto uv : std::array{0, 1, 2, 2, 1, 3})
                        moving.push_back(pose.Position({uv & 1 ? .51f : -.51f, uv & 2 ? 2.376f : -.01f, -.01f}));
                }
            }

            // The local unit quad carries UVs calibrated to the source scans.
            // Scaling or rotating a panel carries those UVs with its surface.
            void Panel(const Placement& p, const Pose& pose)
            {
                const unsigned d = unsigned(p.panel[0]);
                const unsigned u = d == 0 ? 2 : 0, v = d == 1 ? 2 : 1;
                Vec normal{};
                normal[d] = 1;
                const unsigned base = unsigned(shop.vertices.size());
                for (unsigned i = 0; i < 4; ++i)
                {
                    Vec q{};
                    q[u] = i & 1 ? .5f : -.5f;
                    q[v] = i & 2 ? .5f : -.5f;
                    shop.vertices.push_back({pose.Position(q), pose.Normal(normal), p.panel[i & 1 ? 3 : 1],
                                             p.panel[i & 2 ? 4 : 2], {float(p.surface)}});
                }
                Add(Load(p.asset).first, std::array{0u, 1u, 2u, 2u, 1u, 3u}, base, pose.Position({}));
                if (p.divider)
                    divider.push_back(pose.world);
            }

            void Swatches(bool neutral)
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
                };
                swatch("white", 214, 214, 214);
                swatch("red", 181, 47, 37);
                swatch("green", 47, 157, 72);
                swatch("ball", 220, neutral ? 220 : 32, neutral ? 220 : 28);
                swatch("polished", 200, 200, 200, 41, 255);
                swatch("rough", 200, 200, 200, 161, 255);
            }

            void Sphere(const Placement& p, const Pose& pose)
            {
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
                        shop.vertices.push_back({pose.Position(n), pose.Normal(n), u, v, {0, 0, 0, p.mobile ? -1.f : 0.f}});
                        if (y == rows)
                            continue;
                        const unsigned k = y * slices + x, l = y * slices + (x + 1) % slices;
                        if (y)
                            indices.insert(indices.end(), {k, l, k + slices});
                        if (y + 1 < rows)
                            indices.insert(indices.end(), {l, l + slices, k + slices});
                    }
                }
                Add(Load(p.asset).first, indices, base, pose.Position({}));
            }

            void Build(Objects objects)
            {
                std::map<std::uint64_t, const NGIN::Scene::Object*> nodes;
                for (const auto& node : objects)
                    nodes.emplace(node.id, &node);
                for (const auto& node : objects)
                {
                    const auto recipe = node.Annotation("shop");
                    if (recipe.empty())
                        continue;
                    object = node.id;
                    auto matrix = node.local;
                    if (object == 9001)
                        matrix(1, 3) = 0; // Driven separately by Frame::shutter.
                    std::size_t depth{};
                    for (auto id = node.parent; id;)
                    {
                        const auto it = nodes.find(id);
                        if (it == nodes.end() || ++depth >= objects.size())
                            throw std::runtime_error("Invalid shop hierarchy");
                        matrix = it->second->local * matrix;
                        id = it->second->parent;
                    }
                    const Pose pose(matrix);
                    const auto p = Decode(recipe, object);
                    if (p.isPanel)
                        Panel(p, pose);
                    else if (p.sphere)
                        Sphere(p, pose);
                    else
                        Place(p, pose);
                }
                // The fast portal test is valid only for a complete coplanar,
                // axis-aligned divider. Disable it for arbitrary arrangements.
                if (divider.size() == 3)
                {
                    const auto& lintel = *std::ranges::max_element(divider, {}, [](const auto& m) { return m(1, 3); });
                    const auto z = lintel(2, 3);
                    const auto aligned = [&](const auto& m) {
                        return std::abs(m(2, 3) - z) < .001 && std::abs(m(2, 0)) < .001 &&
                               std::abs(m(2, 1)) < .001 && std::abs(m(1, 0)) < .001 && std::abs(m(0, 1)) < .001;
                    };
                    if (std::ranges::all_of(divider, aligned))
                        shop.partition = {float(z), float(lintel(0, 3)), float(std::abs(lintel(0, 0)) * .5),
                                          float(lintel(1, 3) - std::abs(lintel(1, 1)) * .5)};
                }
            }
        };
    } // namespace

    auto ShopPicker::Pick(const std::array<double, 3>& origin, const std::array<double, 3>& direction,
                          std::array<double, 3>& position) const noexcept -> std::uint64_t
    {
        const Math::Vector3D ray{direction[0], direction[1], direction[2]};
        double nearest = std::numeric_limits<double>::infinity();
        std::uint64_t object{};
        for (const auto& range : ranges)
        {
            auto from = origin;
            if (range.motion < 0)
                for (unsigned i = 0; i < 3; ++i)
                    from[i] -= cart[i];
            if (range.motion == 1)
                from[1] -= lift;
            double lo = 0, hi = nearest;
            for (unsigned i = 0; i < 3; ++i)
            {
                if (std::abs(direction[i]) < 1e-12)
                {
                    if (from[i] < range.low[i] || from[i] > range.high[i])
                        hi = -1;
                    continue;
                }
                const auto a = (range.low[i] - from[i]) / direction[i];
                const auto b = (range.high[i] - from[i]) / direction[i];
                lo = std::max(lo, std::min(a, b));
                hi = std::min(hi, std::max(a, b));
            }
            if (lo > hi)
                continue;
            const Math::Vector3D eye{from[0], from[1], from[2]};
            const auto vertex = [&](unsigned i) {
                const auto& p = triangles[i];
                return Math::Vector3D{p[0], p[1], p[2]};
            };
            for (unsigned i = range.first; i < range.first + range.count; i += 3)
            {
                const auto a = vertex(i);
                const auto e = vertex(i + 1) - a, f = vertex(i + 2) - a;
                const auto h = Math::Cross(ray, f);
                const double det = Math::Dot(e, h);
                if (std::abs(det) < 1e-12)
                    continue;
                const auto s = eye - a;
                const auto u = Math::Dot(s, h) / det;
                if (u < 0 || u > 1)
                    continue;
                const auto q = Math::Cross(s, e);
                const auto v = Math::Dot(ray, q) / det;
                if (v < 0 || u + v > 1)
                    continue;
                const auto distance = Math::Dot(f, q) / det;
                if (distance > 0 && distance < nearest)
                {
                    nearest = distance;
                    object = range.object;
                }
            }
        }
        if (object)
            for (unsigned i = 0; i < 3; ++i)
                position[i] = origin[i] + nearest * direction[i];
        return object;
    }

    auto ShopRevision(Objects objects) -> std::uint64_t
    {
        // Only geometry inputs trigger a re-upload. Door lift, lights,
        // circuit switches, display controls and renames stay interactive.
        std::uint64_t hash = 14695981039346656037ull;
        const auto mix = [&](std::uint64_t value) { hash = (hash ^ value) * 1099511628211ull; };
        for (const auto& node : objects)
        {
            mix(node.id);
            mix(node.parent);
            for (unsigned i = 0; i < 12; ++i)
                if (node.id != 9001 || i != 7)
                    mix(std::bit_cast<std::uint64_t>(node.local.Data()[i]));
            mix(std::hash<std::string_view>{}(node.Annotation("shop")));
        }
        return hash;
    }

    auto HasShopGeometry(Objects objects) -> bool
    {
        return std::ranges::any_of(objects, [](const auto& node) { return !node.Annotation("shop").empty(); });
    }

    Shop::Shop(const std::filesystem::path& directory, Settings settings, Objects objects, ShopPicker* picker)
    {
        if (picker)
            *picker = {};
        Workshop workshop{*this, directory, settings.NeedsRays(), picker};
        if (settings.lab)
            workshop.Swatches(settings.neutralBall);
        workshop.Build(objects);
        if (workshop.groups.empty() || (settings.NeedsRays() && triangles.empty()))
            throw std::runtime_error("The interior requires an opaque static surface");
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

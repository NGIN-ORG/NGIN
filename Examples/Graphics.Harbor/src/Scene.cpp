#include "Layout.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <memory>
#include <numbers>
#include <optional>
#include <stdexcept>

namespace Harbor
{
    auto DefaultCache() -> std::filesystem::path
    {
#ifdef _WIN32
        wchar_t* raw = nullptr;
        std::size_t length = 0;
        if (_wdupenv_s(&raw, &length, L"LOCALAPPDATA") == 0 && raw)
        {
            std::unique_ptr<wchar_t, decltype(&std::free)> path(raw, &std::free);
            return std::filesystem::path(path.get()) / L"NGIN" / L"Harbor";
        }
#else
        if (const auto* path = std::getenv("XDG_CACHE_HOME")) return std::filesystem::path(path) / "ngin" / "harbor";
        if (const auto* path = std::getenv("HOME")) return std::filesystem::path(path) / ".cache" / "ngin" / "harbor";
#endif
        return std::filesystem::temp_directory_path() / "NGIN" / "Harbor";
    }

    auto ReadLayout(std::span<const NGIN::Scene::Object> objects) -> Placements
    {
        Placements result;
        for (const auto& obj : objects)
        {
            const auto part = obj.Annotation("harborPart");
            if (part.empty())
                continue;
            unsigned key{};
            const auto end = part.data() + part.size();
            const auto parsed = std::from_chars(part.data(), end, key);
            if (parsed.ec != std::errc{} || parsed.ptr != end || !key)
                throw std::runtime_error("harborPart must be a positive integer");
            auto world = obj.local;
            auto parent = obj.parent;
            std::size_t depth{};
            while (parent)
            {
                const auto it = std::ranges::find(objects, parent, &NGIN::Scene::Object::id);
                if (it == objects.end() || ++depth >= objects.size())
                    throw std::runtime_error("Missing or cyclic harbor parent");
                world = it->local * world;
                parent = it->parent;
            }
            result.push_back({key, obj.id, world});
        }
        return result;
    }

    namespace
    {
        using enum Surface;
        using Color = std::uint32_t;
        constexpr float Pi = std::numbers::pi_v<float>;
        constexpr float Tau = 2 * Pi;
        constexpr Vec3 Up{0, 1, 0}, Front{0, 0, 1};
        constexpr Color Ivory = 0xfff0cf, Sand = 0xe9c797, Umber = 0x75472e, Iron = 0x253c45;
        constexpr Color Spruce = 0x176563, Ink = 0x18394a, Vermilion = 0xcc4432, Brass = 0xf6b845;

        struct Paint
        {
            Surface surface;
            Color color;
            float value = 1;
        };

        constexpr Paint Trim{Plaster, Ivory}, Limestone{Stone, 0xdfbc90}, Timber{Wood, Umber};
        constexpr Paint Rail{Metal, Iron}, Pane{Glass, 0x25445a};

        auto Dot(Vec3 a, Vec3 b) -> float { return a.x * b.x + a.y * b.y + a.z * b.z; }

        auto Radial(float angle) -> Vec3 { return {std::cos(angle), 0, std::sin(angle)}; }

        auto Tint(Paint p) -> Vec3
        {
            const auto channel = [&](unsigned shift)
            {
                return std::min(1.f, float((p.color >> shift) & 255) * (p.value / 255.f));
            };
            return {channel(16), channel(8), channel(0)};
        }

        // Stable procedural variation. Adding a tree cannot move a distant cliff.
        auto Noise(std::uint32_t key) -> float
        {
            key = (key ^ (key >> 16)) * 0x7feb352du;
            key = (key ^ (key >> 15)) * 0x846ca68bu;
            return float((key ^ (key >> 16)) & 65535) / 65535.f;
        }

        struct Breaker
        {
            Vec3 center;
            float width, depth;
            unsigned seed;
        };

        auto AtRest(const Placement& part, Vec3 origin) -> bool
        {
            const auto& m = part.world;
            return m.Linear() == NGIN::Math::AffineMatrix3D{}.Linear() &&
                   float(m(0, 3)) == origin.x && float(m(1, 3)) == origin.y && float(m(2, 3)) == origin.z;
        }

        auto Transform(const Placement& part, Vec3 origin, Vec3 p) -> Vec3
        {
            using namespace NGIN::Math;
            const auto v = TransformPoint(part.world, Vector3<double>{p.x - origin.x, p.y - origin.y, p.z - origin.z});
            return {float(v.X()), float(v.Y()), float(v.Z())};
        }

        struct Model
        {
            Scene mesh;
            std::vector<Breaker> breakers;
            std::optional<std::span<const Placement>> layout;
            Ranges* ranges{};
            std::size_t matched{};
            std::ptrdiff_t phaseCorrection{};

            auto Mark() const -> std::size_t { return mesh.vertices.size(); }

            void Part(unsigned key, Vec3 origin, std::size_t begin, std::size_t first)
            {
                if (!layout)
                    return;
                const auto copies = std::ranges::count(*layout, key, &Placement::key);
                matched += copies;
                const auto count = mesh.indices.size() - first;
                // Boat phases are seeded by original vertex offset, even when a
                // preceding building or boat has been removed or duplicated.
                phaseCorrection += (1 - copies) * std::ptrdiff_t(Mark() - begin);
                std::vector<Vertex> source;
                std::vector<std::uint32_t> indices;
                if (copies != 1)
                {
                    if (copies > 1)
                    {
                        source.assign(mesh.vertices.begin() + begin, mesh.vertices.end());
                        indices.assign(mesh.indices.begin() + first, mesh.indices.end());
                    }
                    mesh.vertices.resize(begin);
                    mesh.indices.resize(first);
                }
                for (const auto& part : *layout)
                {
                    if (part.key != key)
                        continue;
                    const auto base = copies == 1 ? begin : Mark();
                    if (copies > 1)
                    {
                        first = mesh.indices.size();
                        mesh.vertices.insert(mesh.vertices.end(), source.begin(), source.end());
                        for (auto index : indices)
                            mesh.indices.push_back(index + std::uint32_t(base - begin));
                    }
                    if (ranges)
                        ranges->push_back({part.object, first, count});
                    if (AtRest(part, origin))
                        continue;
                    using namespace NGIN::Math;
                    const auto linear = part.world.Linear();
                    const auto inverse = TryInverse(linear);
                    if (!inverse)
                        throw std::runtime_error("Singular harbor transform");
                    const auto normals = Transpose(*inverse);
                    for (auto i = base; i < Mark(); ++i)
                    {
                        auto& v = mesh.vertices[i];
                        v.position = Transform(part, origin, v.position);
                        if (v.boatPhase != 0)
                            v.boatPivot = Transform(part, origin, v.boatPivot);
                        const Vector3<double> original{v.normal.x, v.normal.y, v.normal.z};
                        const auto n = TryNormalize(normals * original).value_or(original);
                        v.normal = {float(n.X()), float(n.Y()), float(n.Z())};
                    }
                    if (Determinant(linear) < 0)
                        for (auto i = first; i < first + count; i += 3)
                            std::swap(mesh.indices[i + 1], mesh.indices[i + 2]);
                }
            }

            // Components are modelled around their own origin with the front
            // facing +Z. Apply the same rigid transform to normals and positions.
            void Place(std::size_t begin, Vec3 position, float angle, float scale = 1)
            {
                const float c = std::cos(angle), s = std::sin(angle);
                const auto rotate = [&](Vec3 p) -> Vec3 { return {p.x * c + p.z * s, p.y, p.z * c - p.x * s}; };
                for (auto i = begin; i < Mark(); ++i)
                {
                    auto& vertex = mesh.vertices[i];
                    vertex.position = position + rotate(vertex.position) * scale;
                    vertex.normal = rotate(vertex.normal);
                    vertex.u *= scale;
                    vertex.v *= scale;
                }
            }

            // Flat faces carry local, metre-scaled planar coordinates. Adjacent
            // triangles of each quad share both a normal and their UV origin.
            void Face(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Paint paint, Vec3 outward, bool triangle = false)
            {
                auto normal = Cross(b - a, c - a);
                if (Dot(normal, normal) < 1.e-14f)
                    return;
                const bool reverse = Dot(normal, outward) < 0;
                normal = Unit(normal) * (reverse ? -1.f : 1.f);
                const auto tint = Tint(paint);
                const auto first = static_cast<std::uint32_t>(Mark());
                const auto add = [&](Vec3 p)
                {
                    const bool top = std::abs(normal.y) > 0.65f;
                    const float u = top || std::abs(normal.z) >= std::abs(normal.x) ? p.x : p.z;
                    mesh.vertices.push_back({p, u / 3, normal, (top ? p.z : -p.y) / 3, tint, paint.surface});
                };
                add(a);
                add(b);
                add(c);
                if (!triangle)
                    add(d);
                const auto emit = [&](unsigned x, unsigned y)
                {
                    mesh.indices.push_back(first);
                    mesh.indices.push_back(first + (reverse ? y : x));
                    mesh.indices.push_back(first + (reverse ? x : y));
                };
                emit(1, 2);
                if (!triangle)
                    emit(2, 3);
            }

            void Tri(Vec3 a, Vec3 b, Vec3 c, Paint paint, Vec3 outward)
            {
                Face(a, b, c, {}, paint, outward, true);
            }

            void Box(Vec3 center, Vec3 size, Paint paint)
            {
                const auto lo = center - size * 0.5f, hi = center + size * 0.5f;
                const Vec3 a{lo.x, lo.y, hi.z}, b{hi.x, lo.y, lo.z}, c{hi.x, lo.y, hi.z};
                const auto h = Up * size.y;
                Face(a, c, hi, a + h, paint, Front);
                Face(lo, b, b + h, lo + h, paint, Front * -1);
                Face(lo, a, a + h, lo + h, paint, {-1, 0, 0});
                Face(b, c, hi, b + h, paint, {1, 0, 0});
                Face(lo + h, a + h, hi, b + h, paint, Up);
                Face(lo, a, c, b, paint, Up * -1);
            }

            // Rings with a zero end radius form a tip, without degenerate faces.
            void Tube(Vec3 a, Vec3 b, float bottom, float top, Paint paint, int sides = 8)
            {
                const auto axis = Unit(b - a);
                const auto x = Unit(Cross(axis, std::abs(axis.z) < 0.9f ? Front : Up));
                const auto z = Cross(x, axis);
                auto last = x;
                for (int i = 1; i <= sides; ++i)
                {
                    const float angle = Tau * float(i) / float(sides);
                    const auto next = i == sides ? x : x * std::cos(angle) + z * std::sin(angle);
                    const auto p = a + last * bottom, q = a + next * bottom;
                    const auto r = b + next * top, s = b + last * top;
                    if (top > 0)
                    {
                        Face(p, q, r, s, paint, next + last);
                        Tri(b, r, s, paint, axis);
                    }
                    else
                        Tri(p, q, b, paint, next + last);
                    Tri(a, q, p, paint, axis * -1);
                    last = next;
                }
            }

            void Rod(Vec3 a, Vec3 b, float radius, Paint paint, int sides = 5)
            {
                Tube(a, b, radius, radius, paint, sides);
            }

            void Column(Vec3 base, float height, float lower, float upper, Paint paint, int sides = 12)
            {
                Tube(base, base + Up * height, lower, upper, paint, sides);
            }

            // Offset latitude rings keep the silhouettes of adjacent boulders
            // and wind-pruned crowns distinct in both the colour and shadow pass.
            void Cluster(Vec3 center, Vec3 size, Paint paint, unsigned seed)
            {
                constexpr int n = 7;
                std::array<Vec3, n> last{}, ring{};
                const auto tip = center + Vec3{size.x * (Noise(seed) - .5f) * .35f, size.y, 0};
                for (int j = 0; j < 3; ++j)
                {
                    const float h = float(j - 1) * .62f;
                    for (int i = 0; i < n; ++i)
                    {
                        const auto k = seed + unsigned(i + j * 17);
                        const auto p = Radial((float(i) + float(j) * .38f + Noise(seed)) * (Tau / n));
                        const float r = (j == 1 ? 1.f : .75f) * (.8f + .35f * Noise(k));
                        ring[i] = center + Vec3{p.x * size.x * r, size.y * (h + .18f * (Noise(k + 59) - .5f)), p.z * size.z * r};
                    }
                    for (int i = 0; i < n; ++i)
                    {
                        const int k = (i + 1) % n;
                        const auto out = ring[i] + ring[k] - center * 2;
                        if (!j)
                            Tri(center - Up * size.y, ring[i], ring[k], paint, Up * -1);
                        else
                        {
                            Tri(last[i], last[k], ring[i], paint, out);
                            Tri(ring[i], last[k], ring[k], paint, out);
                        }
                        if (j == 2)
                            Tri(ring[i], ring[k], tip, paint, Up);
                    }
                    last = ring;
                }
            }

            void Cliff(Vec3 center, float rx, float rz, unsigned seed, Color rock, Color cap, bool distant = false)
            {
                constexpr int n = 22;
                std::array<Vec3, n> lower{}, upper{};
                for (int level = 0; level < 4; ++level)
                {
                    const float h = std::array{-.85f, center.y * .38f, center.y - .22f, center.y}[level];
                    for (int i = 0; i < n; ++i)
                    {
                        const auto k = unsigned(i) + seed;
                        const auto p = Radial((float(i) + Noise(k) * .45f) * (Tau / n));
                        const float r = (1.f + .14f * Noise(k + 113)) *
                            std::array{1.10f, 1.f + .095f * Noise(k + 29), .96f, .92f}[level];
                        const float shift = level == 1 ? (Noise(k + 13) - .5f) * center.y * .45f : 0;
                        upper[i] = {center.x + p.x * rx * r, h + shift, center.z + p.z * rz * r};
                    }
                    for (int i = 0; i < n && level; ++i)
                    {
                        const int j = (i + 1) % n;
                        const auto out = (upper[i] + upper[j]) * .5f - center;
                        const Vec3 normal{out.x, 0, out.z};
                        const float value = .81f + .21f * Noise(seed + unsigned(i + level * 17));
                        const Paint paint{Rock, rock, value};
                        Tri(lower[i], lower[j], upper[j], paint, normal);
                        Tri(lower[i], upper[j], upper[i], {Rock, rock, value * .96f}, normal);
                        if (level == 3)
                            Tri(center, upper[i], upper[j], {distant ? Rock : Leaf, cap}, Up);
                    }
                    lower = upper;
                }
                if (!distant)
                    breakers.push_back({center, rx * 1.15f, rz * 1.15f, seed});
            }

            void Cypress(Vec3 p, float h, unsigned seed)
            {
                Column(p, h * .53f, h * .035f, h * .02f, Timber, 6);
                const float r = h * (.093f + .035f * Noise(seed));
                Cluster(p + Up * (h * .49f), {r, h * .35f, r}, {Leaf, 0x225341}, seed);
                Cluster(p + Up * (h * .73f), {r * .73f, h * .27f, r * .8f}, {Leaf, 0x356840}, seed + 55);
            }

            void Pine(Vec3 p, float h, unsigned seed)
            {
                const auto trunk = p + Vec3{-.08f, .58f, .02f} * h;
                Tube(p, trunk, .052f * h, .028f * h, Timber, 7);
                for (unsigned i = 0; i < 6; ++i)
                {
                    const auto branch = Radial(float(i) * Tau / 5 + float(seed)) * (i == 5 ? .03f : .31f);
                    const auto end = trunk + (branch + Up * (i == 5 ? .35f : .15f + Noise(seed + i) * .15f)) * h;
                    Tube(trunk - Up * (.11f * h), end, .025f * h, .012f * h, Timber, 6);
                    const Color color = std::array<Color, 3>{0x537838, 0x729344, 0x396536}[i % 3];
                    Cluster(end, Vec3{.31f, .16f, .27f} * h, {Leaf, color}, i + seed);
                }
            }

            void Shrub(Vec3 p, float r, unsigned seed)
            {
                const auto color = std::array<Color, 4>{0x879a3b, 0x4d843d, 0x669649, 0x326f46}[seed % 4];
                Cluster(p, Vec3{1, .77f, .85f} * r, {Leaf, color}, seed);
            }

            void Bougainvillea(Vec3 origin, float length, unsigned seed)
            {
                constexpr std::array<Color, 4> flowers{0xc62657, 0xe43471, 0xff6277, 0xca2247};
                for (unsigned i = 0; i < 13; ++i)
                {
                    const float t = float(i) / 12;
                    const auto k = seed + i;
                    const float r = .11f + (.22f - .17f * t) * Noise(k + 36);
                    const auto pos = origin + Vec3{(.42f - .24f * t) * std::sin(1.71f * float(k)),
                                                    -t * length, .071f * Noise(k)};
                    Cluster(pos, {r, r * 1.15f, r}, {Leaf, i % 2 ? 0x376b3bu : 0x599043u}, k);
                    for (unsigned j = 0; j < 3; ++j)
                    {
                        const auto bloom = pos + Radial(float(j) * 1.21f + .38f) * (r * .84f);
                        Cluster(bloom, Vec3{.52f, .57f, .46f} * r, {Leaf, flowers[(k + j) % 4]}, k + j);
                    }
                }
            }

            void ArchedPanel(float x, float y, float z, float w, float h, Paint paint)
            {
                const float r = .5f * w, spring = y + h - r;
                const Vec3 mid{x, spring, z};
                Face({x - r, y, z}, {x + r, y, z}, {x + r, spring, z}, {x - r, spring, z}, paint, Front);
                Vec3 last{x + r, spring, z};
                for (int i = 1; i <= 10; ++i)
                {
                    const float a = Pi * float(i) / 10;
                    const auto next = mid + Vec3{r * std::cos(a), r * std::sin(a), 0};
                    Tri(mid, last, next, paint, Front);
                    last = next;
                }
            }

            void Window(float x, float y, float z, Color shutter, bool flowers = false)
            {
                constexpr float w = .52f, h = .79f;
                Box({x, y, z + .018f}, {w + .10f, h + .10f, .075f}, Trim);
                Box({x, y, z + .06f}, {w, h, .023f}, Pane);
                Box({x, y, z + .081f}, {.026f, h, .026f}, Trim);
                Box({x, y + .14f, z + .081f}, {w, .025f, .026f}, Trim);
                Box({x, y - .46f, z + .07f}, {.76f, .08f, .19f}, Limestone);
                for (float side : {-1.f, 1.f})
                {
                    const float u = x + side * .425f;
                    Box({u, y, z + .05f}, {.215f, h + .045f, .065f}, {Wood, shutter});
                    for (int j : {-1, 0, 1})
                        Box({u, y + float(j) * .23f, z + .09f}, {.207f, .045f, .028f}, {Wood, shutter, .81f});
                }
                if (flowers)
                {
                    Box({x, y - .36f, z + .17f}, {.73f, .16f, .22f}, {Roof, 0xbd5937});
                    for (unsigned j = 0; j < 5; ++j)
                    {
                        const Vec3 pos{x + float(j) * .15f - .3f, y - .24f + .07f * Noise(j), z + .2f};
                        Cluster(pos, {.135f, .11f, .14f}, {Leaf, 0x578336}, j);
                        Cluster(pos + Vec3{.03f, .032f, .073f}, {.08f, .09f, .083f}, {Leaf, 0xe94e67}, j + 90);
                    }
                }
            }

            void Door(float x, float z, Color color, float base = .07f)
            {
                ArchedPanel(x, base, z + .025f, 1, 1.64f, Trim);
                ArchedPanel(x, base, z + .04f, .81f, 1.54f, {Wood, color});
                for (int i = 0; i < 2; ++i)
                    Box({x, base + .34f + .58f * float(i), z + .053f}, {.61f, .43f, .02f}, {Wood, color, .81f});
                Box({x, base, z + .125f}, {1.13f, .095f, .28f}, Limestone);
                Box({x + .29f, base + .66f, z + .084f}, {.056f, .06f, .082f}, {Metal, Brass});
            }

            void Awning(float z, float w, Color stripe)
            {
                constexpr float high = 1.99f;
                for (int i = 0; i < 11; ++i)
                {
                    const float x = w * (float(i) / 11 - .5f), end = x + w / 11;
                    const Paint fabric{Fabric, i % 2 ? Ivory : stripe};
                    const Vec3 a{x, high, z}, b{end, high, z};
                    const auto d = a + Vec3{0, -.33f, .85f}, c = b + Vec3{0, -.33f, .85f};
                    Face(a, b, c, d, fabric, Up);
                    Face(d, c, c - Up * .12f, d - Up * .12f, fabric, Front);
                    Tri(d - Up * .12f, c - Up * .12f, (d + c) * .5f - Up * .18f, fabric, Front);
                }
                for (float x : {-.46f * w, .46f * w})
                    Rod({x, high - .85f, z}, {x, high - .35f, z + .83f}, .022f, Rail);
            }

            void Balcony(float y, float z, float w)
            {
                Box({0, y, z + .225f}, {w, .11f, .53f}, Limestone);
                for (int i = 0; i <= 10; ++i)
                {
                    const float x = w * (float(i) / 10 - .5f);
                    Box({x, y + .26f, z + .47f}, {.027f, .5f, .027f}, Rail);
                }
                Box({0, y + .53f, z + .47f}, {w + .04f, .047f, .047f}, Rail);
                for (float x : {-w / 2, w / 2})
                    Box({x, y + .53f, z + .24f}, {.045f, .047f, .46f}, Rail);
            }

            void Gable(float width, float depth, float eaves, float rise, Paint wall, Color tiles)
            {
                const float w = width * .5f, d = depth * .5f, h = eaves + rise;
                const float x = w + .17f, z = d + .21f;
                for (float s : {-1.f, 1.f})
                {
                    Tri({s * w, eaves, -d}, {s * w, eaves, d}, {s * w, h, 0}, wall, {s, 0, 0});
                    const Vec3 a{-x, h + .085f, 0}, b{x, h + .085f, 0};
                    const Vec3 c{x, eaves, s * z}, f{-x, eaves, s * z};
                    Face(a, b, c, f, {Roof, tiles}, Up);
                    Face(c, f, f - Up * .105f, c - Up * .105f, {Roof, tiles, .74f}, Front * s);
                    Face(a, f, f - Up * .105f, a - Up * .105f, {Roof, tiles, .85f}, {-1, 0, 0});
                    Face(b, c, c - Up * .105f, b - Up * .105f, {Roof, tiles, .9f}, {1, 0, 0});
                    Face(a - Up * .105f, b - Up * .105f, c - Up * .105f, f - Up * .105f, Timber, Up * -1);
                }
                Rod({-x, h + .09f, 0}, {x, h + .09f, 0}, .077f, {Roof, tiles, 1.12f}, 7);
            }

            void House(Vec3 base, float width, float depth, int floors, float yaw,
                       Color stucco, Color shutters, unsigned seed, Color awning = 0)
            {
                const auto mark = Mark(), firstIndex = mesh.indices.size();
                const float h = 2.12f + float(floors - 1) * 1.56f + .32f * Noise(seed);
                const float w = width * .5f, z = depth * .5f;
                const Paint wall{Plaster, stucco};
                Box({0, h * .5f - .05f, 0}, {width, h + .10f, depth}, wall);
                Box({0, .13f, 0}, {width + .055f, .26f, depth + .045f}, Limestone);
                Box({0, h - .18f, 0}, {width + .105f, .13f, depth + .115f}, Trim);
                const Color tiles = std::array<Color, 5>{0xbc5130, 0xd46739, 0xa53d2a, 0xdf7a45, 0xc65332}[seed % 5];
                const float rise = .48f + .30f * Noise(seed + 317);
                Gable(width, depth, h, rise, wall, tiles);
                if (seed % 4)
                {
                    const float x = w * (seed % 2 ? -.6f : .56f);
                    Box({x, h + rise, -.46f}, {.34f, 1.21f, .36f}, wall);
                    Box({x, h + rise + .56f, -.46f}, {.43f, .13f, .45f}, {Roof, tiles});
                    Column({x, h + rise + .625f, -.46f}, .18f, .12f, .13f, {Roof, tiles}, 8);
                }

                const bool centered = width > 3.28f;
                const float dx = centered ? 0 : (seed % 2 ? .46f : -.46f) * w;
                Door(dx, z + .03f, shutters);
                for (float x : {-w * .57f, w * .57f})
                    if (std::abs(x - dx) > .85f)
                        Window(x, .94f, z, shutters, !awning && seed % 3 == 0);
                if (awning)
                    Awning(z + .08f, width - .17f, awning);
                for (int i = 1; i < floors; ++i)
                {
                    const float y = 2.72f + 1.56f * float(i - 1);
                    const int windows = width > 3.7f ? 3 : 2;
                    for (int k = 0; k < windows; ++k)
                    {
                        const float x = width * ((float(k) + .5f) / float(windows) - .5f);
                        Window(x, y, z, shutters, i == 1 && (seed + k) % 4 == 1);
                    }
                    if (seed % 3 == 2 && i == 1)
                        Balcony(y - .61f, z, width * .83f);
                }
                // Side elevations stay visible as the camera travels past the port.
                for (float side : {-1.f, 1.f})
                {
                    const auto sideStart = Mark();
                    for (int i = 0; i < floors; ++i)
                        Window(.05f, i ? 2.72f + 1.56f * float(i - 1) : 1.04f, 0, shutters);
                    Place(sideStart, {side * w, 0, 0}, side * Pi * .5f);
                }
                if (seed == 15 || seed == 6 || seed == 31)
                    Bougainvillea({-w + .07f, h - .18f, z + .08f}, h * .52f, 900 + seed);
                Place(mark, base, yaw);
                Part(100 + seed, base, mark, firstIndex);
            }

            void Lighthouse(Vec3 base)
            {
                const auto mark = Mark(), firstIndex = mesh.indices.size();
                constexpr int n = 28;
                const Paint red{Plaster, 0xd64130};
                Column({0, -.15f, 0}, .45f, 1.62f, 1.49f, Limestone, n);
                Column({0, .29f, 0}, .24f, 1.44f, 1.43f, Trim, n);
                Column({0, .5f, 0}, 3.82f, 1.34f, 1.056f, Trim, n);
                Column({0, 4.32f, 0}, 1.36f, 1.056f, .954f, red, n);
                Column({0, 5.68f, 0}, .99f, .954f, .88f, Trim, n);
                Column({0, 6.66f, 0}, .31f, .93f, 1.30f, Trim, n);
                Column({0, 6.96f, 0}, .14f, 1.39f, 1.39f, Rail, n);
                Column({0, 7.095f, 0}, .45f, .79f, .79f, red, n);
                Column({0, 7.53f, 0}, .10f, .84f, .84f, Rail, n);
                Column({0, 7.62f, 0}, 1.04f, .745f, .745f, {Glow, 0xffc65a}, 12);
                Column({0, 8.65f, 0}, .14f, .90f, .9f, Rail, n);
                Column({0, 8.78f, 0}, .61f, .94f, .17f, {Metal, 0x225661}, 16);
                Column({0, 9.38f, 0}, .53f, .045f, .032f, Rail, 8);
                Cluster({0, 9.48f, 0}, {.135f, .135f, .135f}, {Metal, Brass}, 172);
                for (int i = 0; i < 18; ++i)
                {
                    const auto p = Radial(float(i) * Tau / 18), q = Radial(float(i + 1) * Tau / 18);
                    Rod(p * 1.29f + Up * 7.08f, p * 1.29f + Up * 7.73f, .026f, Rail);
                    for (float y : {7.38f, 7.72f})
                        Rod(p * 1.29f + Up * y, q * 1.29f + Up * y, .023f, Rail);
                }
                for (int i = 0; i < 12; ++i)
                {
                    const auto p = Radial(float(i) * Tau / 12) * .744f;
                    Rod(p + Up * 7.6f, p + Up * 8.67f, .053f, Rail, 6);
                }
                Door(0, 1.304f, Vermilion, .48f);
                for (int i = 0; i < 3; ++i)
                    Box({0, float(i) * .16f + .075f, 1.97f - float(i) * .24f}, {1.23f, .16f, .63f}, Limestone);
                for (int i = 0; i < 7; ++i)
                {
                    const auto s = Mark();
                    const float y = 1.12f + float(i) * .76f;
                    ArchedPanel(0, -.03f, 0, .43f, .82f, Trim);
                    ArchedPanel(0, 0, .014f, .321f, .71f, Pane);
                    Box({0, .31f, .035f}, {.33f, .035f, .035f}, Trim);
                    Box({0, -.027f, .03f}, {.48f, .07f, .12f}, Limestone);
                    const float angle = 1.70f + float(i) * 1.30f;
                    const float r = 1.39f - y * .074f;
                    Place(s, {r * std::sin(angle), y, r * std::cos(angle)}, angle);
                }
                Place(mark, base, .21f);
                Part(1, base, mark, firstIndex);
            }

            void BellTower(Vec3 base)
            {
                const auto mark = Mark(), firstIndex = mesh.indices.size();
                const Paint ochre{Plaster, 0xffdd9d};
                Box({0, 1.93f, 0}, {1.73f, 3.98f, 1.73f}, ochre);
                for (float y : {3.45f, 3.74f, 5.64f, 5.86f})
                    Box({0, y, 0}, {1.96f, .17f, 1.96f}, Trim);
                for (float x : {-.69f, .69f})
                    for (float z : {-.69f, .69f})
                        Box({x, 4.69f, z}, {.35f, 1.82f, .35f}, ochre);
                for (int i = 0; i < 4; ++i)
                {
                    const auto facade = Mark();
                    ArchedPanel(0, 1.5f, .873f, .49f, 1.14f, Trim);
                    ArchedPanel(0, 1.54f, .89f, .34f, .98f, Pane);
                    for (int j = 0; j < 10; ++j)
                    {
                        const auto arc = [](int k, float r) -> Vec3
                        {
                            const float a = float(k) * Pi / 10;
                            return {r * std::cos(a), 4.97f + r * std::sin(a), .88f};
                        };
                        Face(arc(j, .51f), arc(j + 1, .51f), arc(j + 1, .72f), arc(j, .72f), Trim, Front);
                    }
                    Place(facade, {}, float(i) * Pi / 2);
                }
                Rod({0, 4.91f, 0}, {0, 5.77f, 0}, .057f, Rail);
                Column({0, 4.39f, 0}, .66f, .42f, .18f, {Metal, 0xbd7930});
                Column({0, 4.35f, 0}, .12f, .48f, .45f, {Metal, Brass});
                for (int j = 0; j < 4; ++j)
                {
                    const auto s = Mark();
                    Tri({-1, 5.94f, 1}, {1, 5.94f, 1}, {0, 7.27f, 0}, {Roof, 0xcb4f2c}, Front);
                    Place(s, {}, float(j) * Pi / 2);
                }
                Rod({0, 7.16f, 0}, {0, 7.98f, 0}, .045f, {Metal, Brass});
                Rod({-.24f, 7.72f, 0}, {.24f, 7.72f, 0}, .046f, {Metal, Brass});
                Place(mark, base, -.12f);
                Part(2, base, mark, firstIndex);
            }

            void Bridge()
            {
                const auto mark = Mark();
                constexpr float radius = 1.035f, pitch = 2.48f, spring = 1.21f, height = 3.09f;
                const Paint stone{Stone, 0xc49971};
                for (int i = 0; i < 4; ++i)
                {
                    const float x = pitch * (float(i) - 1.5f);
                    Box({x, 1.33f, 0}, {pitch - 2 * radius, 3.52f, 1.48f}, stone);
                    Box({x, .11f, 0}, {.68f, .55f, 1.68f}, {Stone, 0xb28765});
                    Box({x, spring, 0}, {.56f, .18f, 1.68f}, Limestone);
                }
                for (int i = -1; i <= 1; ++i)
                {
                    const float x = float(i) * pitch;
                    const auto arc = [x](int j, float r, float z)
                    {
                        const float angle = float(j) * Pi / 15;
                        return Vec3{x + std::cos(angle) * r, spring + r * std::sin(angle), z};
                    };
                    for (int j = 0; j < 15; ++j)
                    {
                        const auto a = arc(j, radius, .74f), b = arc(j + 1, radius, .74f);
                        Face(a, b, b - Front * 1.48f, a - Front * 1.48f, stone, Vec3{x, spring, 0} - a);
                        for (float side : {-1.f, 1.f})
                        {
                            const auto p = arc(j, radius, side * .74f), q = arc(j + 1, radius, side * .74f);
                            Face(p, q, {q.x, height, q.z}, {p.x, height, p.z}, stone, Front * side);
                            const float r = radius + (j == 7 ? .325f : .21f);
                            const float z = side * .79f;
                            Face(arc(j, radius, z), arc(j + 1, radius, z), arc(j + 1, r, z), arc(j, r, z),
                                 {Stone, 0xf3d4a3, .88f + .12f * Noise(unsigned(j))}, Front * side);
                        }
                    }
                }
                Box({0, height, 0}, {7.95f, .14f, 1.72f}, Limestone);
                for (float side : {-1.f, 1.f})
                {
                    Box({0, height + .27f, side * .724f}, {7.95f, .42f, .21f}, stone);
                    for (int i = -9; i <= 9; ++i)
                        Box({float(i) * .418f, height + .52f, side * .724f}, {.408f, .095f, .283f}, Limestone);
                }
                Place(mark, {-6.41f, 0, 3.05f}, -.05f);

                // Landing and stairs cut across the seaward face of the bluff.
                Box({-9.83f, 1.48f, 3.06f}, {1.19f, 3.31f, 1.70f}, stone);
                Box({-9.83f, 3.14f, 3.06f}, {1.28f, .13f, 1.74f}, Limestone);
                constexpr Vec3 start{-9.84f, 3.2f, 3.14f};
                constexpr Vec3 step{-.224f, .1825f, .008f};
                for (int i = 0; i < 17; ++i)
                {
                    const auto p = start + step * float(i);
                    Box({p.x, p.y * .5f, p.z}, {.225f, p.y, 1.19f}, stone);
                    Box(p, {.236f, .064f, 1.27f}, Limestone);
                    if (i % 2 == 0)
                        Rod(p + Front * .59f, p + Front * .59f + Up * .58f, .024f, Rail);
                }
                Rod(start + Vec3{0, .58f, .59f}, start + step * 16 + Vec3{0, .58f, .59f}, .033f, Rail);
                Box({-13.55f, 5.79f, 2.64f}, {1.28f, .67f, 2.53f}, stone);
                Box({-13.55f, 6.12f, 2.64f}, {1.35f, .08f, 2.57f}, Limestone);
                for (int i = 0; i < 5; ++i)
                    Shrub({-13.99f, 6.21f, 1.89f + .41f * float(i)}, .31f, 975 + i);
                Bougainvillea({-13.37f, 6.12f, 3.92f}, 1.78f, 412);
                Bougainvillea({-11.26f, 4.26f, 3.85f}, 1.13f, 681);
                for (int i = 0; i <= 8; ++i)
                {
                    const float x = -12.94f + .4f * float(i);
                    Rod({x, 6.04f, 2.27f}, {x, 6.65f, 2.27f}, .022f, Rail);
                }
                for (float y : {6.36f, 6.65f})
                    Rod({-12.94f, y, 2.27f}, {-9.74f, y, 2.27f}, .023f, Rail);
            }

            void Quay()
            {
                constexpr float left = -2.95f, right = 12.05f, z = 5.1f;
                Box({4.55f, .31f, 1.97f}, {15, 1.4f, 6.26f}, {Stone, 0xb88c63});
                Box({4.55f, 1.02f, 1.97f}, {15.14f, .145f, 6.36f}, Limestone);
                for (int i = 0; i < 30; ++i)
                {
                    const auto x = left + .25f + float(i) * .5f;
                    Box({x, 1.07f, z + .02f}, {.489f, .15f, .32f},
                        {Stone, 0xe7c69a, .86f + Noise(unsigned(i)) * .14f});
                    if (i % 5 == 1)
                    {
                        Box({x, .47f, z + .085f}, {.32f, 1.08f, .21f}, {Stone, 0xbe9974});
                        Column({x, 1.14f, z - .12f}, .27f, .075f, .087f, Rail, 8);
                        Column({x, 1.4f, z - .12f}, .062f, .13f, .115f, Rail, 8);
                    }
                }
                for (float x : {left, right})
                    for (int i = 0; i < 11; ++i)
                        Box({x, 1.07f, z - .39f - float(i) * .5f}, {.24f, .15f, .49f}, Limestone);

                // The bridge lands on a high terrace. Steps descend to the stalls
                // along the water, with a second flight down to the moorings.
                Box({-1.77f, 2.11f, 1.62f}, {2.64f, 2.1f, 5.68f}, {Stone, 0xbf9670});
                Box({-1.77f, 3.12f, 1.62f}, {2.75f, .12f, 5.74f}, Limestone);
                ArchedPanel(-1.77f, 1.09f, 4.47f, 1.67f, 1.84f, Limestone);
                ArchedPanel(-1.77f, 1.09f, 4.48f, 1.38f, 1.69f, {Wood, Ink});
                for (float side : {-1.f, 1.f})
                {
                    Box({-1.77f + side * .337f, 1.61f, 4.5f}, {.654f, 1.06f, .043f}, {Wood, Spruce});
                    for (float y : {1.32f, 1.97f})
                        Box({-1.77f + side * .337f, y, 4.534f}, {.57f, .057f, .04f}, Rail);
                }
                for (int i = -2; i <= 2; ++i)
                    Box({-1.77f + float(i) * .19f, 2.37f, 4.51f}, {.028f, .43f, .04f}, {Metal, Brass});
                Bougainvillea({-2.81f, 3.21f, 4.54f}, 1.21f, 913);
                for (int i = 0; i < 12; ++i)
                {
                    const float h = (12 - float(i)) * .17f;
                    Box({-.34f + float(i) * .222f, 1.091f + .5f * h, 4.12f}, {.223f, h, 1.04f}, Limestone);
                }
                for (int i = 0; i < 6; ++i)
                {
                    const float h = (6 - float(i)) * .18f;
                    Box({5.47f, .5f * h, z + .22f + float(i) * .24f}, {1.89f, h, .251f}, Limestone);
                }
                for (float x : {-.89f, 3.6f, 7.94f, 11.93f})
                {
                    const float y = x < 0 ? 3.18f : 1.10f;
                    const Vec3 p{x, y, x < 0 ? 3.86f : 4.61f};
                    Column(p, 1.74f, .046f, .033f, Rail, 7);
                    Column(p, .25f, .085f, .073f, Rail, 7);
                    Column(p + Up * 1.71f, .33f, .107f, .16f, {Glow, 0xffc460}, 5);
                    Column(p + Up * 2.035f, .15f, .20f, .03f, Rail, 5);
                }
            }

            void Cafe(Vec3 position, Color stripe)
            {
                const auto mark = Mark(), firstIndex = mesh.indices.size();
                Column({}, 2.02f, .031f, .031f, Timber, 6);
                Column({0, .54f, 0}, .055f, .407f, .407f, Trim, 14);
                for (int i = 0; i < 12; ++i)
                {
                    const auto a = Radial(float(i) * Tau / 12) * .864f + Up * 1.74f;
                    const auto b = Radial(float(i + 1) * Tau / 12) * .864f + Up * 1.74f;
                    const Paint fabric{Fabric, i % 2 ? Ivory : stripe};
                    Tri({0, 2.08f, 0}, a, b, fabric, Up);
                    Face(a, b, b - Up * .096f, a - Up * .096f, fabric, a + b - Up * 3.48f);
                    Rod(a, {0, 2.057f, 0}, .012f, Timber, 4);
                }
                for (float side : {-1.f, 1.f})
                {
                    const float x = side * .61f;
                    Box({x, .32f, 0}, {.37f, .046f, .39f}, {Wood, Spruce});
                    for (float z : {-.158f, .158f})
                    {
                        Box({x + side * .161f, .33f, z}, {.044f, .66f, .043f}, Timber);
                        Box({x - side * .161f, .16f, z}, {.044f, .32f, .043f}, Timber);
                    }
                    Box({x + side * .161f, .594f, 0}, {.041f, .128f, .39f}, {Wood, Spruce});
                }
                Place(mark, position, -.16f);
                Part(3, position, mark, firstIndex);
            }

            void Jetty(Vec3 p, int planks, float angle)
            {
                const auto mark = Mark();
                const float length = .245f * float(planks);
                for (float side : {-1.f, 1.f})
                {
                    Box({side * .49f, .804f, length / 2}, {.14f, .17f, length}, Timber);
                    for (int j = 0; j < planks; j += 5)
                    {
                        const float z = .15f + float(j) * .245f;
                        Column({side * .687f, -.34f, z}, 1.58f, .087f, .09f, Timber, 7);
                        for (float y : {1.065f, 1.121f})
                            Column({side * .687f, y, z}, .037f, .1f, .1f, {Fabric, Sand}, 7);
                        if (j + 5 < planks)
                            Rod({-.68f, .18f, z}, {.67f, .8f, z}, .059f, Timber);
                    }
                }
                for (int i = 0; i < planks; ++i)
                    Box({0, .919f, .126f + float(i) * .245f}, {1.31f + .035f * Noise(i), .085f, .23f},
                        {Wood, 0xb27a4d, .79f + .21f * Noise(i + 11)});
                Place(mark, p, angle);
            }

            void Bunting(Vec3 a, Vec3 b)
            {
                constexpr std::array<Color, 5> colors{Vermilion, Ivory, 0x239ca8, Brass, 0xe75742};
                auto previous = a;
                for (unsigned i = 1; i <= 19; ++i)
                {
                    const float t = float(i) / 19;
                    const auto next = a + (b - a) * t - Up * (2.76f * t * (1 - t));
                    Rod(previous, next, .011f, Timber, 4);
                    const auto mid = (previous + next) * .5f;
                    Tri(previous * .82f + mid * .18f, next * .82f + mid * .18f,
                        mid + Vec3{.04f, -.27f - .09f * Noise(i), .086f}, {Fabric, colors[i % 5]}, Front);
                    previous = next;
                }
            }

            void Cargo(Vec3 pos, int count)
            {
                for (int i = 0; i < count; ++i)
                {
                    const auto mark = Mark();
                    Box({0, .213f, 0}, {.52f, .424f, .48f}, {Wood, 0xc58649});
                    for (float side : {-1.f, 1.f})
                    {
                        Box({.22f * side, .213f, 0}, {.055f, .45f, .525f}, Timber);
                        Box({0, .21f + .18f * side, .248f}, {.452f, .044f, .03f}, Timber);
                    }
                    Rod({-.198f, .049f, .27f}, {.20f, .38f, .27f}, .032f, Timber, 4);
                    Place(mark, pos + Vec3{float(i % 2) * .57f, float(i / 2) * .448f, 0}, .12f * float(i));
                }
            }

            void Sail(Vec3 head, Vec3 tack, Vec3 clew, Color cloth, Color edge, float wind)
            {
                // A triangular lattice with a bowed leech and broad draft.
                // Keep all three attachment points on the rigging.
                constexpr int n = 11;
                const auto point = [=](int row, int col)
                {
                    const float u = float(row) / n, v = float(col) / n, w = 1 - u - v;
                    const float billow = 4 * v * (u + w) * (.31f + .66f * u) + 2.6f * u * w * v;
                    return head * u + clew * v + tack * w + Front * (wind * billow);
                };
                for (int i = 0; i < n; ++i)
                    for (int j = 0; j < n - i; ++j)
                    {
                        const auto a = point(i, j), b = point(i + 1, j), c = point(i, j + 1);
                        const Paint paint{Fabric, i == 1 || i == n - 2 ? edge : cloth};
                        Tri(a, b, c, paint, Front);
                        if (j + i + 1 < n)
                            Tri(b, point(i + 1, j + 1), c, paint, Front);
                    }
            }

            void Boat(unsigned key, Vec3 position, float angle, float scale, Color hull, Color cloth, Color stripe, bool rigged)
            {
                const auto mark = Mark(), firstIndex = mesh.indices.size();
                constexpr int n = 12;
                std::array<Vec3, 5> previous{};
                for (int i = 0; i <= n; ++i)
                {
                    const float t = float(i) / n;
                    const float x = (t - .5f) * 5.32f;
                    const float beam = .74f * (.57f * (1 - t) + .75f * std::sin(t * Pi)) + .014f;
                    const float sheer = .54f + .19f * std::pow(2 * t - 1, 2.f) + .13f * t * t;
                    const std::array<Vec3, 5> ring{Vec3{x * .92f, -.25f, .51f * beam},
                        Vec3{x * .967f, .08f, .82f * beam}, Vec3{x * .99f, sheer - .21f, beam * .995f},
                        Vec3{x, sheer - .09f, beam}, Vec3{x, sheer, beam * 1.01f}};
                    const auto side = [](Vec3 p, float s) -> Vec3 { return {p.x, p.y, s * p.z}; };
                    const std::array<Paint, 4> skin{Paint{Wood, 0x642e24}, Paint{Wood, hull}, Trim, Timber};
                    if (i)
                    {
                        for (float sign : {-1.f, 1.f})
                            for (int j = 0; j < 4; ++j)
                                Face(side(previous[j], sign), side(ring[j], sign), side(ring[j + 1], sign),
                                     side(previous[j + 1], sign), skin[j], Front * sign);
                        Face(previous[4], ring[4], side(ring[4], -1), side(previous[4], -1), {Wood, 0xcd945b}, Up);
                    }
                    if (i == 0 || i == n)
                        for (int j = 0; j < 4; ++j)
                            Face(ring[j], side(ring[j], -1), side(ring[j + 1], -1), ring[j + 1], skin[j],
                                 {i ? 1.f : -1.f, 0, 0});
                    previous = ring;
                }
                if (rigged)
                {
                    Box({-.54f, .71f, 0}, {1.49f, .34f, .91f}, Trim);
                    Box({-.55f, .901f, 0}, {1.61f, .085f, 1.03f}, {Wood, hull});
                    for (int i = 0; i < 3; ++i)
                        for (float side : {-1.f, 1.f})
                            Box({-1.05f + float(i) * .49f, .74f, side * .46f}, {.32f, .151f, .023f}, Pane);
                    constexpr Vec3 head{.36f, 6.25f, 0}, jib{.41f, 5.68f, .085f};
                    Tube({.36f, .49f, 0}, head, .054f, .027f, Timber, 7);
                    Rod({.38f, 1.27f, 0}, {-2.29f, 1.41f, 0}, .044f, Timber, 6);
                    Rod(head, {2.58f, .85f, 0}, .014f, Rail);
                    Rod(head, {-2.5f, .73f, 0}, .012f, Rail);
                    Rod({.36f, 3.87f, 0}, {.04f, .58f, .739f}, .012f, Rail);
                    Sail({.296f, 5.97f, 0}, {.296f, 1.32f, 0}, {-2.23f, 1.47f, 0}, cloth, stripe, .55f);
                    Sail(jib, {.69f, 1.08f, .045f}, {2.49f, .964f, .04f}, Ivory, stripe, .38f);
                    Tri(head, head - Up * .35f, head + Vec3{-.9f, -.10f, .11f}, {Fabric, stripe}, Front);
                    for (int i = 0; i < 3; ++i)
                        Cluster({-.24f + float(i) * .57f, .41f, .76f}, {.079f, .19f, .085f}, Trim, unsigned(i));
                }
                else
                {
                    for (int i = -1; i <= 1; ++i)
                        Box({float(i) * 1.07f, .68f, 0}, {.35f, .08f, 1.1f}, Timber);
                    Rod({-1.74f, .75f, -.28f}, {1.63f, .83f, .41f}, .046f, Trim);
                }
                Place(mark, position, angle, scale);
                for (auto i = mark; i < Mark(); ++i)
                {
                    mesh.vertices[i].boatPivot = position;
                    mesh.vertices[i].boatPhase = 1.f + Tau * Noise(static_cast<unsigned>(std::ptrdiff_t(mark) + phaseCorrection));
                }
                Part(key, position, mark, firstIndex);
            }

            void Coast()
            {
                // Three limestone shelves step down from the lighthouse to
                // the strand. The gap below the bridge remains open to the sea.
                Cliff({-11.65f, 6.12f, -1.65f}, 4.93f, 4.57f, 941, 0xb89371, 0x99a051);
                Cliff({-14.6f, 3.8f, -1.6f}, 3.45f, 4.28f, 98, 0xc3a17a, 0x789244);
                Cliff({-9.83f, 3.16f, .16f}, 2.1f, 2.58f, 520, 0xd1a87f, 0x96a053);
                Cliff({-10.31f, 3.14f, 2.74f}, 1.08f, 1.24f, 248, 0xb79070, 0xb6a663);
                Cliff({-13.23f, 1.75f, 2.4f}, 2.48f, 2.04f, 332, 0xb58561, 0x8e9848);
                Cliff({-17.45f, 1.31f, -.3f}, 2.1f, 2.8f, 178, 0xc79c78, 0x829046);
                Cliff({-6.1f, 2.68f, -5.3f}, 6.8f, 5.15f, 10, 0xb5876a, 0x88a04d);
                Cliff({1.7f, 3.22f, -4.13f}, 10.37f, 5.07f, 685, 0xb3815f, 0x9ea752);
                Cliff({-.27f, 5.19f, -6.9f}, 8.59f, 4.92f, 419, 0xce9f76, 0x9baa52);
                Cliff({9.92f, 2.08f, -2.63f}, 5.79f, 5.12f, 125, 0xcc9968, 0x87964e);
                Cliff({9.37f, 3.61f, -4.13f}, 4.16f, 3.59f, 846, 0xbe8d67, 0x849b4e);
                Cliff({14.51f, 1.15f, -1.63f}, 2.04f, 3.86f, 993, 0xc89874, 0x9c9b57);

                // Broken, sun-bleached faces and lower waterline boulders.
                for (unsigned i = 0; i < 91; ++i)
                {
                    const bool east = i >= 56;
                    const float t = float(east ? i - 56 : i) / (east ? 35.f : 56.f);
                    const float angle = t * (east ? 2.59f : 2.35f) + (east ? -.96f : .65f);
                    auto p = Radial(angle);
                    const float r = .37f + .98f * Noise(i + 902);
                    p = (east ? Vec3{13.1f, 0, -1.14f} : Vec3{-12.46f, 0, -.92f}) +
                        Vec3{(east ? 3.01f : 5.7f) * p.x, 0, (east ? 4.39f : 4.66f) * p.z};
                    p = p + Radial(angle) * (1.84f * Noise(i + 228));
                    if (!east && p.x > -9.55f && p.z < 4.2f)
                        continue;
                    p.y = .03f + .54f * Noise(i + 331);
                    Cluster(p, Vec3{1.01f, .56f + .45f * Noise(i), .79f} * r,
                            {Rock, 0xc19777, .70f + .32f * Noise(i + 49)}, 70 + i);
                    if (i % 3 == 0)
                        breakers.push_back({p, r, r * .8f, i * 19});
                }
                // A few detached stacks frame the head of the bay.
                for (unsigned i = 0; i < 10; ++i)
                {
                    const float r = .27f + Noise(i + 374);
                    const Vec3 p{16.13f + 2.76f * Noise(i + 62), .02f, 2.31f + 2.28f * Noise(i + 11)};
                    Cluster(p, {r, r * 1.13f, r}, {Rock, 0xc39c75}, i + 72);
                    breakers.push_back({p, r, r, 46 + i});
                }

                for (unsigned i = 0; i < 19; ++i)
                {
                    const auto d = Radial(.02f + float(i) * .145f);
                    const auto p = Vec3{-11.65f, 6.15f, -1.65f} + Vec3{d.x * 4.32f, 0, d.z * 3.98f};
                    if (p.z < 1.8f || p.x < -12.9f)
                        Shrub(p, .34f + Noise(332 + i) * .36f, i);
                }
                for (unsigned i = 0; i < 29; ++i)
                {
                    const float t = float(i) / 29;
                    const Vec3 p{12.99f + Noise(i + 52) * 1.23f, 2.1f, -4.9f + 5.55f * t};
                    Shrub(p, .29f + Noise(i + 167) * .47f, 320 + i);
                }
                Pine({-14.61f, 6.03f, -1.62f}, 3.17f, 94);
                Pine({-8.74f, 6.05f, -.79f}, 2.54f, 164);
                Pine({-14.02f, 1.63f, 2.74f}, 2.87f, 46);
                Pine({-16.24f, 3.75f, -1.19f}, 2.85f, 20);
                Pine({-6.39f, 2.53f, -.79f}, 3.53f, 38);
                Pine({-4.41f, 3.05f, -.91f}, 3.42f, 205);
                Pine({13.18f, 2.02f, .28f}, 3.61f, 73);
                Pine({13.86f, 1.95f, -2.49f}, 3.11f, 140);
                Pine({10.68f, 3.56f, -5.15f}, 3.96f, 193);
                Pine({4.54f, 5.08f, -7.7f}, 3.53f, 217);
                for (unsigned i = 0; i < 9; ++i)
                {
                    const Vec3 p{-6.41f + 1.56f * float(i), 5.07f, -8.13f + Noise(i) * .79f};
                    Cypress(p, 2.87f + 1.97f * Noise(i + 31), i + 44);
                }
                for (float x : {-13.91f, -13.27f, -8.03f})
                    Cypress({x, 6.01f, -2.58f}, 3.25f + .44f * std::sin(x), unsigned(-x * 7));
                for (float x : {-6.72f, -3.58f, 4.54f, 6.28f})
                    Cypress({x, 5.03f, -4.64f}, 3.31f + .45f * std::cos(x), unsigned(90 + x * 7));
                for (float x : {12.4f, 12.96f})
                    Cypress({x, 2.02f, -1.84f}, 3.81f + .63f * std::cos(x * 2), unsigned(x * 7));
            }

            void Town()
            {
                Lighthouse({-11.54f, 6.12f, -.97f});
                House({-9.18f, 6.12f, -3.64f}, 2.76f, 2.12f, 1, -.26f, 0xf6d095, Spruce, 2);
                // The upper lane follows the ridge, then bends down to the east.
                House({-5.22f, 5.17f, -5.52f}, 2.51f, 2.56f, 2, -.13f, 0xffd691, 0x476c6a, 4);
                House({-2.22f, 5.17f, -5.07f}, 2.97f, 2.83f, 2, -.12f, 0xe99373, Spruce, 12);
                House({.66f, 5.17f, -5.74f}, 2.48f, 3.04f, 2, .09f, 0xffe6b5, 0x385b79, 3);
                BellTower({2.72f, 5.16f, -5.45f});
                House({5.22f, 5.16f, -5.78f}, 2.63f, 2.64f, 1, .14f, 0xe9a867, Ink, 19);
                House({8.01f, 3.59f, -4.57f}, 2.66f, 2.37f, 2, .17f, 0xf8d9af, 0x437a66, 23);
                House({11.11f, 3.59f, -3.35f}, 2.82f, 2.79f, 1, .32f, 0xeeb370, Spruce, 7);

                House({-5.67f, 2.64f, -2.37f}, 2.61f, 2.34f, 2, .10f, 0xf2bc74, Spruce, 13);
                House({-2.72f, 3.19f, -1.87f}, 2.78f, 2.50f, 2, -.08f, 0xf0cdac, 0x41705c, 1);
                House({.26f, 3.19f, -1.47f}, 2.70f, 2.69f, 3, -.06f, 0xe79366, 0x254967, 22);
                House({3.31f, 3.19f, -1.44f}, 3.05f, 2.32f, 2, .13f, 0xffdfa0, 0x327778, 6);
                House({6.28f, 3.19f, -1.37f}, 2.39f, 2.43f, 2, .10f, 0xf3b690, 0x2d6c6d, 25);
                House({9.38f, 2.06f, -.73f}, 3.04f, 2.53f, 2, .09f, 0xf7d293, Ink, 28);

                House({-1.77f, 3.18f, 1.20f}, 2.32f, 2.08f, 1, -.06f, 0xe4b373, 0x2e7970, 31);
                House({1.23f, 1.095f, 2.04f}, 2.9f, 2.34f, 2, -.026f, 0xffe0b0, Spruce, 14, 0xc54335);
                House({4.51f, 1.095f, 1.88f}, 3.31f, 2.42f, 2, .035f, 0xd78862, 0x244858, 15, 0xedb339);
                House({7.82f, 1.095f, 2.09f}, 2.93f, 2.16f, 1, -.051f, 0xa2c2b5, 0x315b6d, 8, 0x207875);
                House({10.68f, 1.095f, 1.87f}, 2.41f, 2.08f, 2, .095f, 0xfada91, Spruce, 16);

                Bridge();
                Quay();
                Jetty({.39f, 0, 5.12f}, 11, -.061f);
                Jetty({9.85f, 0, 5.12f}, 21, .075f);
                Cargo({2.71f, 1.09f, 4.39f}, 3);
                Cargo({9.83f, .96f, 6.07f}, 1);
                Cargo({8.54f, 1.1f, 4.61f}, 2);
                Cafe({10.61f, 1.1f, 4.03f}, Vermilion);
                Bunting({-1.87f, 5.12f, 2.53f}, {3.41f, 4.51f, 3.23f});
                Bunting({5.67f, 4.48f, 3.22f}, {10.61f, 4.12f, 3.11f});
                for (unsigned i = 0; i < 5; ++i)
                {
                    const Vec3 pos{std::array{-.17f, 2.85f, 6.29f, 9.40f, 11.74f}[i], 1.093f, 3.39f};
                    Column(pos, .36f, .145f, .22f, {Roof, 0xc45c35}, 9);
                    Shrub(pos + Up * .41f, .28f, i + 7);
                }
            }

            void Mooring(unsigned key, Vec3 origin, Vec3 bow, Vec3 anchor, float radius)
            {
                if (!layout)
                    Rod(bow, anchor, radius, {Fabric, Sand});
                else
                    for (const auto& part : *layout)
                        if (part.key == key)
                            Rod(AtRest(part, origin) ? bow : Transform(part, origin, bow), anchor, radius, {Fabric, Sand});
            }

            void Fleet()
            {
                Boat(11, {-7.37f, 0, 9.02f}, -.27f, 1.02f, 0x1d526c, 0xffe9bb, 0xd34f32, true);
                Boat(12, {5.61f, 0, 8.85f}, .35f, .76f, Vermilion, 0xffecc2, 0x23858a, true);
                Boat(13, {13.82f, 0, 5.88f}, -.79f, .75f, 0x237874, 0xe9b567, 0xb44331, true);
                Boat(14, {-15.06f, 0, 7.67f}, .65f, .64f, 0xaf4432, 0xfff1d8, 0xe6a13d, true);
                Boat(15, {2.43f, 0, 6.18f}, -.17f, .49f, 0x15776c, 0, 0, false);
                Boat(16, {11.49f, 0, 7.17f}, 1.34f, .57f, 0x2b6f93, 0, 0, false);
                Boat(17, {-7.31f, 0, 5.06f}, .11f, .45f, 0xb1422f, 0, 0, false);
                Mooring(11, {-7.37f, 0, 9.02f}, {-4.77f, .82f, 9.74f}, {-4.19f, .1f, 10.51f}, .023f);
                Mooring(12, {5.61f, 0, 8.85f}, {7.48f, .63f, 8.15f}, {9.42f, 1.07f, 8.93f}, .022f);
                constexpr std::array<Vec3, 4> buoys{{{-4.19f, .04f, 10.51f}, {-12.31f, .04f, 7.79f},
                                                     {1.68f, .04f, 11.38f}, {13.89f, .04f, 8.69f}}};
                for (unsigned i = 0; i < buoys.size(); ++i)
                {
                    const auto p = buoys[i];
                    Cluster(p, {.128f, .173f, .13f}, {Fabric, i % 2 ? Vermilion : Brass}, i + 463);
                    Column(p + Up * .125f, .073f, .069f, .056f, Trim, 6);
                }
            }

            void Gulls()
            {
                constexpr std::array<Vec3, 4> flock{{{-6.97f, 13.42f, 1.65f}, {-4.78f, 14.19f, 2.45f},
                                                     {-3.31f, 12.77f, 2.97f}, {-.58f, 13.58f, 1.07f}}};
                constexpr Paint white{Gull, 0xfff9e9};
                for (unsigned i = 0; i < flock.size(); ++i)
                {
                    const auto begin = Mark();
                    Cluster({}, {.078f, .075f, .241f}, white, 111 + i);
                    Cluster({0, .036f, .19f}, {.065f, .067f, .083f}, white, 741 + i);
                    Tube({0, .043f, .24f}, {0, .028f, .342f}, .032f, 0, {Gull, Brass}, 5);
                    Tri({-.13f, .046f, -.34f}, {.13f, .046f, -.34f}, {0, 0, -.09f}, white, Up);
                    for (float side : {-1.f, 1.f})
                    {
                        const float bend = .179f + side * (.086f * std::sin(float(i) * 2.54f));
                        const Vec3 a{side * .34f, bend, .14f}, b{side * .42f, bend, -.11f};
                        const Vec3 c{side * .672f, bend - .023f, .022f}, d{side * .71f, bend - .072f, -.134f};
                        Face({0, 0, .1f}, a, b, {0, 0, -.14f}, white, Up);
                        Face(a, c, d, b, {Gull, 0xb4c3ce}, Up);
                        Tri(c, {side * .92f, bend - .14f, -.22f}, d, {Gull, 0x253346}, Up);
                    }
                    Place(begin, flock[i], .62f + float(i) * .17f, .69f + .2f * Noise(i + 128));
                    // The vertex shader uses a common flight phase per bird and
                    // bends only its wingtips. The torso and beak move together.
                    const float yaw = .62f + float(i) * .17f;
                    const Vec3 across{std::cos(yaw), 0, -std::sin(yaw)};
                    for (auto k = begin; k < Mark(); ++k)
                    {
                        auto& vertex = mesh.vertices[k];
                        vertex.u = float(i);
                        vertex.v = std::clamp((std::abs(Dot(vertex.position - flock[i], across)) - .103f) * 1.64f, 0.f, 1.f);
                    }
                }
            }

            void Headlands()
            {
                // Three staggered coastlines. Each cross-section runs from a
                // submerged toe to a broken ridge, then down its far slope.
                const auto ridge = [&](float left, float right, float depth, float height, Color rock, unsigned seed)
                {
                    constexpr unsigned sections = 106;
                    std::array<Vec3, 5> last{};
                    for (unsigned i = 0; i <= sections; ++i)
                    {
                        const float t = float(i) / float(sections);
                        const float x = left + (right - left) * t;
                        const float fade = std::min({1.f, t * 9.f, (1.f - t) * 9.f});
                        const float peak = height * fade * (.57f + .17f * std::sin(x * .162f + float(seed)) +
                            .071f * std::cos(x * .47f) + .041f * std::sin(x * 1.09f) + .075f * Noise(i + seed));
                        const float z = depth + 2.8f * std::sin(x * .2f) + .52f * Noise(i + 2 + seed);
                        const std::array<Vec3, 5> current{{
                            {x, -.72f, z + 6.f + Noise(i + 15) * .57f},
                            {x, peak * .29f, z + 4.19f + .4f * Noise(i + 117)},
                            {x, peak * .62f, z + .86f * Noise(i + 25) + 1.31f},
                            {x, peak, z},
                            {x, -.72f, z - 8.f}}};
                        if (i)
                        {
                            for (unsigned j = 0; j < 4; ++j)
                            {
                                const Paint face{Rock, rock, .95f + .043f * Noise(seed + i + j)};
                                const auto out = j == 3 ? Up - Front : Up + Front;
                                Tri(last[j], current[j], current[j + 1], face, out);
                                Tri(last[j], current[j + 1], last[j + 1], face, out);
                            }
                        }
                        last = current;
                    }
                };
                ridge(-130, 130, -70, 12.7f, 0x98b1be, 39);
                ridge(-105, -13, -41, 7.6f, 0x76979f, 601);
                ridge(11, 118, -44, 8.1f, 0x719398, 77);
                ridge(-67, -27, -26, 3.4f, 0x63877e, 179);
                ridge(25, 64, -28, 3.9f, 0x628378, 313);
            }

            void Sea()
            {
                mesh.shadowIndexCount = static_cast<std::uint32_t>(mesh.indices.size());
                for (const auto& wave : breakers)
                {
                    constexpr unsigned segments = 46;
                    const auto point = [&](unsigned i, float spread)
                    {
                        const auto d = Radial(Tau * float(i) / float(segments));
                        const float r = 1.f + .041f * Noise(wave.seed + i);
                        return Vec3{wave.center.x + d.x * (wave.width * r + spread), .055f,
                                    wave.center.z + d.z * (wave.depth * r + spread)};
                    };
                    for (unsigned i = 0; i < segments; ++i)
                    {
                        if (Noise(wave.seed + i / 3) < .42f || Noise(i + wave.seed * 7) < .17f)
                            continue;
                        const float width = .058f + .128f * Noise(i + 360 + wave.seed);
                        Face(point(i, 0), point(i + 1, 0), point(i + 1, width * .65f), point(i, width),
                             {Foam, 0xe1fff3}, Up);
                    }
                }
                Face({-200, 0, -200}, {-200, 0, 200}, {200, 0, 200}, {200, 0, -200}, {Water, 0x218fa2}, Up);
            }
        };
        auto Generate(Model& model) -> Scene
        {
            model.mesh.vertices.reserve(240000);
            model.mesh.indices.reserve(390000);
            model.Headlands();
            model.Coast();
            model.Town();
            model.Fleet();
            model.Gulls();
            model.Sea();
            if (model.layout && model.matched != model.layout->size())
                throw std::runtime_error("Unknown harborPart key");
            return std::move(model.mesh);
        }
    }

    auto BuildScene() -> Scene
    {
        Model model;
        return Generate(model);
    }

    auto BuildScene(std::span<const Placement> layout, Ranges* ranges) -> Scene
    {
        Model model;
        model.layout = layout;
        model.ranges = ranges;
        return Generate(model);
    }
}

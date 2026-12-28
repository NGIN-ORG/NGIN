#include "Geometry.hpp"
#include "Ravine.hpp"
#include <NGIN/Math/Vector.hpp>
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <numbers>
#include <stdexcept>

namespace Meadow
{
    namespace
    {
        using V = NGIN::Math::Vector3F;
        constexpr float Tau = 2 * std::numbers::pi_v<float>;

        struct Stream
        {
            std::ifstream input;
            void Read(void* dst, std::size_t n)
            {
                if (!input.read(static_cast<char*>(dst), n))
                    throw std::runtime_error("Missing or incomplete Alder Reach tree kit");
            }
        };

        // This is the private output of cook-trees.mjs. Never cast mapped
        // bytes to Vertex. Quantized source and GPU layouts are independent.
        struct Point
        {
            std::int16_t position[3], uv[2];
            std::int8_t normal[3];
            std::uint8_t rgb[3], wind[4];
        };
        static_assert(sizeof(Point) == 20 && sizeof(unsigned) == 4 && std::endian::native == std::endian::little);

        void LoadTrees(Geometry& result, const std::filesystem::path& path)
        {
            Stream file{std::ifstream(path, std::ios::binary)};
            char magic[8];
            file.Read(magic, 8);
            if (std::string_view(magic, 8) != "ALDER001")
                throw std::runtime_error("Unsupported tree kit version");
            for (unsigned id = 101; id <= 104; ++id)
            {
                unsigned header[3];
                file.Read(header, sizeof(header));
                const auto [part, nv, ni] = header;
                if (part != id || !nv || nv > 500000 || !ni || ni > 1500000 || ni % 3)
                    throw std::runtime_error("Invalid tree part header");
                auto& mesh = result.models.emplace_back();
                mesh.id = id;
                std::vector<Point> source(nv);
                file.Read(source.data(), nv * sizeof(Point));
                mesh.vertices.reserve(nv);
                for (const auto& p : source)
                {
                    auto& v = mesh.vertices.emplace_back();
                    v = {p.position[0] / 2048.f, p.position[1] / 2048.f, p.position[2] / 2048.f, p.normal[0] / 127.f,
                         p.normal[1] / 127.f,    p.normal[2] / 127.f,    p.uv[0] / 1024.f,       p.uv[1] / 1024.f,
                         p.rgb[0] / 128.f,       p.rgb[1] / 128.f,       p.rgb[2] / 128.f,       p.wind[3] / 255.f};
                    if (v.nx * v.nx + v.ny * v.ny + v.nz * v.nz < .5f)
                        throw std::runtime_error("Invalid tree normal");
                }
                mesh.indices.resize(ni);
                file.Read(mesh.indices.data(), ni * sizeof(unsigned));
                for (auto index : mesh.indices)
                    if (index >= nv)
                        throw std::runtime_error("Invalid tree vertex index");
                for (auto* tex : {&mesh.albedo, &mesh.normal})
                {
                    tex->resize(512 * 512 * 4);
                    file.Read(tex->data(), tex->size());
                }
            }
            if (file.input.peek() != EOF)
                throw std::runtime_error("Unexpected tree kit data");
        }

        struct Dice
        {
            unsigned seed;
            auto Float(float a = 0, float b = 1) -> float
            {
                seed = 1664525u * seed + 1013904223u;
                return a + (b - a) * float(seed >> 8) / 16777216.f;
            }
        };

        constexpr V Up{0, 1, 0};
        auto Unit(V v) -> V
        {
            const float length = std::sqrt(v.X() * v.X() + v.Y() * v.Y() + v.Z() * v.Z());
            return length > .00001f ? v * (1.f / length) : Up;
        }

        auto Add(Model& m, V p, V n, V c, float bend = 0) -> unsigned
        {
            m.vertices.push_back({p.X(), p.Y(), p.Z(), n.X(), n.Y(), n.Z(), p.X(), p.Z(), c.X(), c.Y(), c.Z(), bend});
            return unsigned(m.vertices.size() - 1);
        }

        void Quad(Model& m, unsigned a, unsigned b, unsigned c, unsigned d)
        {
            m.indices.insert(m.indices.end(), {a, b, c, a, c, d});
        }

        void Beam(Model& m, V center, V x, V y, V z, V color, bool timber = true)
        {
            const std::array<V, 3> axes{x * .5f, y * .5f, z * .5f};
            const auto first = m.vertices.size();
            for (unsigned i = 0; i < 3; ++i)
                for (float sign : {-1.f, 1.f})
                {
                    const V p = center + axes[i] * sign, a = axes[(i + 1) % 3] * sign, b = axes[(i + 2) % 3];
                    const V n = Unit(axes[i]) * sign;
                    const auto k = Add(m, p - a - b, n, color);
                    Add(m, p + a - b, n, color);
                    Add(m, p + a + b, n, color);
                    Add(m, p - a + b, n, color);
                    Quad(m, k, k + 1, k + 2, k + 3);
                }
            if (!timber)
                return;
            // Project the grain in metres along the longest axis, including
            // the diagonal brace. Offset every plank to cut a different face.
            if (NGIN::Math::Dot(y, y) > NGIN::Math::Dot(x, x))
                std::swap(x, y);
            const V along = Unit(x), across = Unit(y) + Unit(z);
            for (auto i = first; i < m.vertices.size(); ++i)
            {
                auto& v = m.vertices[i];
                const V pos = V{v.x, v.y, v.z} - center;
                v.u = NGIN::Math::Dot(pos, along) + center.X() + center.Y() * 3.2f;
                // Reserve V > 4 for sawn wood. Other fittings retain local XZ.
                v.v = NGIN::Math::Dot(pos, across) + 8.f + float(first / 24) * .427f;
            }
        }

        void Box(Model& m, float x, float y, float z, float w, float h, float d, V color, bool timber = true)
        {
            Beam(m, V{x + w * .5f, y + h * .5f, z + d * .5f}, V{w, 0, 0}, V{0, h, 0}, V{0, 0, d}, color, timber);
        }

        void Boulder(Model& m, Dice& rng, V at, V size, V color, unsigned sides = 8)
        {
            const auto start = unsigned(m.vertices.size());
            for (unsigned i = 0; i <= 4; ++i)
                for (unsigned j = 0; j < sides; ++j)
                {
                    const float t = Tau * j / sides + .31f * i, f = Tau * (i * .125f - .25f);
                    const V n{std::cos(t) * std::cos(f), std::sin(f), std::sin(t) * std::cos(f)};
                    const float s = rng.Float(.82f, 1.14f);
                    Add(m, at + V{n.X() * size.X(), n.Y() * size.Y(), n.Z() * size.Z()} * s, n,
                        color * rng.Float(.76f, 1.09f));
                    if (i)
                    {
                        const auto a = start + (i - 1) * sides + j, b = start + (i - 1) * sides + (j + 1) % sides;
                        Quad(m, a, a + sides, b + sides, b);
                    }
                }
        }

        auto Track(float x, float z) -> float
        {
            return std::abs(x - .43f * std::sin(.54f * z) - .08f * std::sin(z * 1.67f)) - .64f -
                   .11f * std::sin(z * 1.17f);
        }

        void Soil(Model& m)
        {
            Dice rng{521};
            // Dense central samples with a continuous apron for the distant hills.
            constexpr int N = 190;
            auto coord = [](int i) {
                const float f = float(std::abs(i)), d = std::max(f - 140.f, 0.f);
                return std::copysign(f * .13f + d * d * .087f, float(i));
            };
            for (int i = -N; i <= N; ++i)
                for (int j = -N; j <= N; ++j)
                {
                    const float x = coord(j), z = coord(i), y = Ground(x, z);
                    const V n =
                        Unit(V{Ground(x - .1f, z) - Ground(x + .1f, z), .2f, Ground(x, z - .1f) - Ground(x, z + .1f)});
                    const float track = std::max(Track(x, z), std::abs(z) - 15.f);
                    const float verge = std::clamp(.65f + 3.1f * track + rng.Float(-.28f, .28f), 0.f, 1.f);
                    const float patch = .86f + .12f * std::sin(x * .63f + z * .41f) + .09f * std::cos(z * 2.7f);
                    const V c = V{.255f, .156f, .081f} * (1 - verge) + V{.079f, .138f, .019f} * (verge * patch);
                    unsigned a = Add(m, V{x, y, z}, n, c * rng.Float(.75f, 1.16f));
                    if (i != -N && j != -N)
                        Quad(m, a - 2 * N - 2, a - 1, a, a - 2 * N - 1);
                }
            for (int i = 0; i < 630; ++i)
            {
                const float z = rng.Float(-14, 15), x = .43f * std::sin(.54f * z) + rng.Float(-.93f, .93f);
                const float r = rng.Float(.009f, .051f);
                Boulder(m, rng, V{x, Ground(x, z), z}, V{r, r * .33f, r * .75f},
                        V{.22f, .17f, .11f} * rng.Float(.62f, 1.6f), 5);
            }
        }

        void Blade(Model& m, V at, float angle, float h, float r, float bend, V c)
        {
            const V across{std::cos(angle), 0, std::sin(angle)};
            const V side = across * r, lean = V{-across.Z(), 0, across.X()} * bend;
            const auto n = Unit(V{across.Z(), .66f, -across.X()});
            const V mid = at + Up * (h * .57f) + lean * .23f;
            const auto k = Add(m, at - side, n, c * .26f);
            Add(m, at + side, n, c * .26f);
            Add(m, mid + side * .74f, n, c * .90f, .26f);
            Add(m, mid - side * .74f, n, c, .26f);
            Add(m, at + Up * h + lean, Unit(n + Up * .75f), c * 1.45f, .86f);
            Quad(m, k, k + 1, k + 2, k + 3);
            m.indices.insert(m.indices.end(), {k + 3, k + 2, k + 4});
        }

        void Blossom(Model& flowers, Dice& rng, V at, float h)
        {
            const V tip = at + Up * h;
            Blade(flowers, at, 0, h, .005f, .005f, V{.065f, .23f, .025f});
            const bool daisy = rng.Float() < .28f;
            const V petal = daisy ? V{.88f, .84f, .72f} : V{.98f, .54f, .012f};
            const int petals = daisy ? 9 : 5;
            const float size = rng.Float(.022f, .049f);
            const float angle = rng.Float(-.8f, .8f);
            for (int j = 0; j < petals; ++j)
            {
                float t = Tau * j / petals;
                const V stem{std::cos(t), .27f + angle * std::sin(t), std::sin(t)};
                const V span = V{-std::sin(t), angle * std::cos(t), std::cos(t)} * (size * (daisy ? .22f : .41f));
                const V n = Unit(V{0, 1, -angle});
                auto k = Add(flowers, tip, n, V{.94f, .31f, .012f}, .86f);
                Add(flowers, tip + stem * (size * .77f) + span, n, petal, .86f);
                Add(flowers, tip + stem * size, n, petal, .86f);
                Add(flowers, tip + stem * (size * .77f) - span, n, petal, .86f);
                Quad(flowers, k, k + 1, k + 2, k + 3);
            }
        }

        void Field(Model& grass, Model& flowers)
        {
            Dice rng{21};
            grass.vertices.reserve(1350000);
            grass.indices.reserve(2450000);
            for (int i = 0; i < 54000; ++i)
            {
                const float x = rng.Float(-17, 17), z = rng.Float(-18, 17);
                const float edge = Track(x, z) + rng.Float(-.14f, .14f);
                if (edge < 0 && rng.Float() > .013f)
                    continue;
                const float cover = std::clamp(edge * 2.4f, .12f, 1.f);
                const float stripe = .5f + .26f * std::sin(x * .8f + z * 1.3f) + .21f * std::sin(x * 2.8f - z * .7f);
                const float height = cover * rng.Float(.15f, .46f) * (.63f + .8f * stripe);
                const V c =
                    V{.035f + .099f * stripe, .121f + .12f * stripe, .009f + .012f * stripe} * rng.Float(.5f, 1.4f);
                for (int j = 0; j < 6; ++j)
                {
                    const float u = x + rng.Float(-.14f, .14f), v = z + rng.Float(-.14f, .14f);
                    const auto p = V{u, Ground(u, v) - .028f, v};
                    const float a = rng.Float(0, Tau), length = height * rng.Float(.6f, 1.23f);
                    const float r = rng.Float(.005f, .017f), bend = length * rng.Float(.13f, .87f);
                    Blade(grass, p, a, length, r, bend, j == 0 && stripe > .6f ? V{.24f, .21f, .045f} : c);
                }
                if (stripe < .34f || edge < .035f || rng.Float() > .092f)
                    continue;
                const V at{x, Ground(x, z) - .02f, z};
                const float h = height + .12f;
                Blossom(flowers, rng, at, h);
            }
        }

        void Structures(Geometry& g)
        {
            Dice rng{124};
            auto get = [&](unsigned id) -> Model& { return g.models[id - 101]; };
            Boulder(get(108), rng, V{0, .23f, 0}, V{.73f, .56f, .6f}, V{.28f, .258f, .18f}, 11);
            const V oak{.31f, .153f, .051f}, end{.47f, .3f, .145f}, iron{.033f, .036f, .039f};
            Model& gate = get(109);
            for (float y : {.12f, .51f, .9f})
                Box(gate, 0, y, -.057f, 2.96f, .14f, .114f, oak * rng.Float(.8f, 1.3f));
            for (float x : {0.f, 1.405f, 2.81f})
                Box(gate, x, .04f, -.089f, .15f, 1.1f, .178f, oak);
            Beam(gate, V{1.48f, .58f, .089f}, V{2.72f, .81f, 0}, V{-.034f, .113f, 0}, V{0, 0, .063f}, oak * 1.1f);
            for (float y : {.17f, .935f})
            {
                Box(gate, -.105f, y, .09f, .69f, .063f, .026f, iron, false);
                for (float x : {.06f, .49f})
                    Boulder(gate, rng, V{x, y + .032f, .12f}, V{.021f, .02f, .017f}, iron * 2.f, 6);
            }
            Box(gate, 2.69f, .918f, .092f, .5f, .069f, .073f, iron, false);
            Box(gate, 2.79f, .89f, .164f, .12f, .14f, .014f, V{.85f, .25f, .025f}, false);
            Dice bolts{315};
            for (float x : {.075f, 1.48f, 2.885f})
                for (float y : {.19f, .58f, .97f})
                {
                    if (y > .9f && x > 2.f)
                        continue;
                    const float z = std::abs(y - .58f - (x - 1.48f) * .298f) < .06f ? .126f : .092f;
                    Boulder(gate, bolts, V{x, y, z}, V{.017f, .017f, .008f}, iron * 1.9f, 8);
                }
            Model& pier = get(110);
            Box(pier, -.107f, -.21f, -.107f, .214f, 1.61f, .214f, oak * .65f);
            Box(pier, -.115f, 1.39f, -.115f, .23f, .04f, .23f, end);
            Model& log = get(111);
            for (unsigned i = 0; i < 18; ++i)
            {
                float a = Tau * i / 18;
                const V n{0, std::cos(a), std::sin(a)};
                V p = V{0, .197f, 0} + n * rng.Float(.206f, .245f);
                const V bark = V{.112f, .061f, .028f} * rng.Float(.62f, 1.3f);
                Add(log, p + V{-2.19f, 0, 0}, n, bark);
                Add(log, p + V{2.19f, 0, 0}, n, bark);
                const unsigned k = i * 2, b = (k + 2) % 36;
                Quad(log, k, b, b + 1, k + 1);
            }
            for (unsigned j = 0; j < 2; ++j)
            {
                const auto k = Add(log, V{j ? 2.19f : -2.19f, .197f, 0}, V{j ? 1.f : -1.f, 0, 0}, end);
                for (unsigned i = 0; i < 18; ++i)
                    log.indices.insert(log.indices.end(), {k, 2 * i + j, (2 * i + 2) % 36 + j});
            }
            for (int j = 0; j < 16; ++j)
            {
                const float x = rng.Float(-2.01f, 2.01f);
                Boulder(log, rng, V{x, .394f, .031f}, V{.18f, .05f, .117f}, V{.074f, .11f, .014f}, 6);
            }
            Model& survey = get(112);
            Box(survey, -.072f, 0, -.072f, .144f, 1.77f, .144f, oak);
            Box(survey, -.36f, 1.13f, -.1f, .72f, .44f, .2f, iron, false);
            Box(survey, -.323f, 1.16f, .101f, .646f, .38f, .008f, V{.83f, .209f, .012f}, false);
            // Two painted survey digits, distinguishable from either end of the trail.
            for (int digit = 0; digit < 2; ++digit)
            {
                for (int i = 0; i < 7; ++i)
                {
                    if ((!digit && i == 1) || (digit && i == 6))
                        continue;
                    const float x = (digit ? .045f : -.219f);
                    const bool h = i < 3;
                    Box(survey, x + (!h && i >= 5 ? .132f : 0), 1.209f + (h ? i * .124f : ((i - 3) % 2) * .124f), .11f,
                        h ? .166f : .034f, h ? .034f : .157f, .004f, V{.91f, .86f, .69f}, false);
                }
            }
            Model& rail = get(113);
            for (float y : {.4f, .9f})
                Box(rail, 0, y, -.05f, 3, .12f, .1f, oak * .67f);
            Box(rail, 2.86f, -.25f, -.07f, .14f, 1.45f, .14f, oak * .57f);
        }

        // Project the cooked oak into a depth-tested crown for the backdrop.
        // Use the source cutout, vertex colour and slope, leaving the actual
        // sunlight to the same shader as the close foliage.
        void BakeSilhouette(Model& out, const Geometry& g)
        {
            constexpr unsigned N = 512;
            std::vector<float> depth(N * N, -100.f);
            out.albedo.resize(4 * N * N);
            for (int part = 0; part < 2; ++part)
            {
                const auto& src = g.models[part];
                for (std::size_t i = 0; i < src.indices.size(); i += 3)
                {
                    const auto& a = src.vertices[src.indices[i]];
                    const auto& b = src.vertices[src.indices[i + 1]];
                    const auto& c = src.vertices[src.indices[i + 2]];
                    auto px = [](float x) { return (x + 7.f) * 36.f; };
                    auto py = [](float y) { return 510.f - 48.f * y; };
                    const float ax = px(a.x), bx = px(b.x), cx = px(c.x);
                    const float ay = py(a.y), by = py(b.y), cy = py(c.y);
                    const float area = (bx - ax) * (cy - ay) - (cx - ax) * (by - ay);
                    if (std::abs(area) < .00001f)
                        continue;
                    const int left = std::max(0, int(std::min({ax, bx, cx})));
                    const int top = std::max(0, int(std::min({ay, by, cy})));
                    const int right = std::min(int(N) - 1, int(std::max({ax, bx, cx})));
                    const int bottom = std::min(int(N) - 1, int(std::max({ay, by, cy})));
                    for (int y = top; y <= bottom; ++y)
                        for (int x = left; x <= right; ++x)
                        {
                            const float s = x + .5f - ax, t = y + .5f - ay;
                            const float v = (s * (cy - ay) - t * (cx - ax)) / area;
                            const float w = (t * (bx - ax) - s * (by - ay)) / area, u = 1 - v - w;
                            if (u < 0 || v < 0 || w < 0)
                                continue;
                            const unsigned k = x + y * N;
                            auto blend = [&](float Vertex::* p) { return a.*p * u + b.*p * v + c.*p * w; };
                            const float z = blend(&Vertex::z);
                            if (z < depth[k])
                                continue;
                            auto wrap = [](float n) {
                                return static_cast<unsigned>(std::floor(n * 512) + 16384) & 511;
                            };
                            const auto texel = 4 * (wrap(blend(&Vertex::u)) + N * wrap(blend(&Vertex::v)));
                            if (src.albedo[texel + 3] < 110)
                                continue;
                            depth[k] = z;
                            const float ao = .74f + .27f * std::clamp(blend(&Vertex::y) * .10f, 0.f, 1.f) +
                                             .12f * blend(&Vertex::ny);
                            int channel = 0;
                            for (auto p : {&Vertex::r, &Vertex::g, &Vertex::b})
                            {
                                const float mult = ao * std::sqrt(std::max(0.f, blend(p)));
                                out.albedo[4 * k + channel] =
                                    static_cast<unsigned char>(std::min(255.f, mult * src.albedo[texel + channel]));
                                ++channel;
                            }
                            out.albedo[4 * k + 3] = 255;
                        }
                }
            }
        }

        void Woodland(Geometry& g)
        {
            auto& m = g.models[13];
            BakeSilhouette(m, g);
            Dice rng{512};
            for (int i = 0; i < 1140; ++i)
            {
                const float a = rng.Float(0, Tau), radius = rng.Float(21.f, 133.f);
                const float x = std::cos(a) * radius, z = std::sin(a) * radius;
                if (std::abs(x) < 17 && std::abs(z) < 23)
                    continue;
                if (x > 8 && z < -18 && std::sin(z * .079f + x * .14f) > .18f)
                    continue;
                const float y = Ground(x, z) - .44f;
                const float scale = rng.Float(.53f, 1.29f);
                const float h = 10.667f * scale;
                const float w = 7.11f * scale * rng.Float(.63f, 1.1f);
                const V c =
                    V{rng.Float(.64f, 1.18f), rng.Float(.76f, 1.04f), rng.Float(.65f, 1.26f)} * rng.Float(.66f, 1.f);
                const float rotation = rng.Float(0, Tau);
                for (unsigned j = 0; j < 3; ++j)
                {
                    const float angle = rotation + Tau * j / 6;
                    const V d{w * std::cos(angle), 0, w * std::sin(angle)};
                    const unsigned k = unsigned(m.vertices.size());
                    for (int vertex = 0; vertex < 4; ++vertex)
                    {
                        const V side = d * (vertex % 2 ? 1.f : -1.f);
                        Add(m, V{x, y, z} + side + Up * (vertex / 2 * h), Unit(side + Up * (vertex / 2 * h)),
                            c * (vertex < 2 ? .55f : 1.f), vertex < 2 ? 0.f : .11f);
                        m.vertices.back().u = float(vertex % 2);
                        m.vertices.back().v = float(1 - vertex / 2);
                    }
                    Quad(m, k, k + 1, k + 3, k + 2);
                }
            }
        }
    } // namespace

    auto TreeKit(const std::filesystem::path& file) -> Geometry
    {
        Geometry g;
        LoadTrees(g, file);
        auto& crown = g.models.emplace_back();
        BakeSilhouette(crown, g);
        return g;
    }

    auto LoadGeometry(const std::filesystem::path& file) -> Geometry
    {
        Geometry g;
        LoadTrees(g, file);
        g.models.resize(14);
        for (unsigned i = 4; i < g.models.size(); ++i)
            g.models[i].id = 101 + i;
        Soil(g.models[4]);
        Field(g.models[5], g.models[6]);
        Structures(g);
        Woodland(g);
        return g;
    }
} // namespace Meadow

// Keep both landscapes on the same blade, stone, tree and silhouette builders.
#include "Ravine.inl"

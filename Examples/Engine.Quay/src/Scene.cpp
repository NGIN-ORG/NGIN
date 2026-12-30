#include "Quay.hpp"
#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>
#include <utility>

namespace Quay
{
    namespace
    {
        constexpr auto Tau = 2.f * std::numbers::pi_v<float>;
        constexpr V X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
        // Linear reflectances. Emitting surfaces use unexposed HDR radiance.
        constexpr V Iron{.042f, .053f, .061f}, Copper{.31f, .126f, .042f}, Rope{.32f, .22f, .122f};
        constexpr V Pine{.32f, .145f, .062f}, Teal{.038f, .172f, .195f}, Rust{.38f, .072f, .035f};
        constexpr V Cream{.73f, .68f, .53f}, Warm{14.f, 6.6f, 2.1f}, Ice{1.8f, 3.8f, 6.2f};
        struct Builder : Model
        {
            const Snapshot& snapshot;
            Lights lights;
            unsigned motion{}, seed{1907};
            Builder(const Snapshot& scene, Lights lamps) : snapshot(scene), lights(lamps) {}

            struct Range { std::size_t vertex, index; };
            auto Start() const -> Range { return {vertices.size(), indices.size()}; }

            // Generate before applying the placement, even on deletion.
            // This preserves the random sequence of every later group.
            void Place(Range start, unsigned id, V anchor)
            {
                for (const auto& item : snapshot.objects)
                {
                    if (item.id != id) continue;
                    const auto& m = item.current;
                    const auto inverse = NGIN::Math::TryInverse(m);
                    if (!inverse) throw std::invalid_argument("Singular pier placement");
                    for (auto k = start.vertex; k < vertices.size(); ++k)
                    {
                        auto& v = vertices[k];
                        auto& p = v.positionMotion;
                        auto& normal = v.normalMaterial;
                        const auto point = NGIN::Math::TransformPoint(m, NGIN::Math::Vector3D{
                            p[0] - anchor.X(), p[1] - anchor.Y(), p[2] - anchor.Z()});
                        const auto component = [&](int axis)
                        {
                            return float(normal[0] * (*inverse)(0, axis) + normal[1] * (*inverse)(1, axis) +
                                         normal[2] * (*inverse)(2, axis));
                        };
                        const V n = Normalize(V{component(0), component(1), component(2)});
                        p = {float(point.X()), float(point.Y()), float(point.Z()), p[3]};
                        normal = {n.X(), n.Y(), n.Z(), normal[3]};
                        for (unsigned j = 0; j < 3; ++j) v.color[j] *= item.tint.channels[j];
                    }
                    return;
                }
                vertices.resize(start.vertex);
                indices.resize(start.index);
            }

            void PlaceLamp(Range start, unsigned id, V anchor, float gain)
            {
                for (const auto& light : lights)
                {
                    if (light.id != id) continue;
                    const auto& p = light.position;
                    const auto offset = V{p[0], p[1], p[2]} - anchor;
                    for (auto k = start.vertex; k < vertices.size(); ++k)
                    {
                        auto& v = vertices[k];
                        v.positionMotion[0] += offset.X();
                        v.positionMotion[1] += offset.Y();
                        v.positionMotion[2] += offset.Z();
                        if (v.normalMaterial[3] == float(Glow))
                        {
                            v.normalMaterial[3] = light.enabled && light.intensity > 0 ? float(Glow) : float(Paint);
                            for (unsigned j = 0; j < 3; ++j)
                                v.color[j] = v.normalMaterial[3] == float(Glow) ? light.color[j] * light.intensity * gain : .32f;
                        }
                    }
                    return;
                }
                vertices.resize(start.vertex);
                indices.resize(start.index);
            }
            auto Random(float a = 0, float b = 1) -> float
            {
                seed = 1664525u * seed + 1013904223u;
                return a + (b - a) * (float(seed >> 8) / 16777216.f);
            }
            void Face(V a, V b, V c, V d, V tint, Surface type)
            {
                const V n = Normalize(Cross(b - a, c - a));
                const auto base = unsigned(vertices.size());
                for (auto p : {a, b, c, d})
                    vertices.push_back({{p.X(), p.Y(), p.Z(), float(motion)},
                                        {n.X(), n.Y(), n.Z(), float(type)},
                                        {tint.X(), tint.Y(), tint.Z(), 1.f}});
                indices.insert(indices.end(), {base, base + 1, base + 2});
                if (d != a && d != c)
                    indices.insert(indices.end(), {base, base + 2, base + 3});
            }
            void Panel(V p, V a, V b, V c, Surface type) { Face(p - a - b, p + a - b, p + a + b, p - a + b, c, type); }
            void Timber(V p, V x, V y, V z, V c, Surface type = Boards)
            {
                if (type == Boards && x.Y() != 0)
                    type = Strut;
                std::array<V, 3> a{x * .5f, y * .5f, z * .5f};
                for (unsigned i = 0; i < 3; ++i)
                    for (float s : {-1.f, 1.f})
                        Panel(p + a[i] * s, a[(i + 1) % 3] * s, a[(i + 2) % 3], c, type);
            }
            void Box(V p, V size, V c, Surface type = Metal)
            {
                Timber(p, X * size.X(), Y * size.Y(), Z * size.Z(), c, type);
            }
            void Pipe(V a, V b, float r, V c, Surface type = Metal, unsigned count = 10, float ratio = 1.f)
            {
                const V n = Normalize(b - a);
                const V d = Normalize(Cross(n, std::abs(n.Y()) > .95f ? X : Y)) * r, e = Cross(n, d);
                V q = d;
                for (unsigned i = 1; i <= count; ++i)
                {
                    const float t = Tau * i / count;
                    const V v = d * std::cos(t) + e * std::sin(t);
                    Face(a + q, a + v, b + v * ratio, b + q * ratio, c, type);
                    if (type != Cord)
                    {
                        Face(a, a + v, a + q, a, c, type);
                        Face(b, b + q * ratio, b + v * ratio, b, c, type);
                    }
                    q = v;
                }
            }
            void Line(V a, V b, float sag, float thickness, V c, bool bulbs = false)
            {
                V q = a;
                for (int i = 1; i <= 24; ++i)
                {
                    const float f = i / 24.f;
                    const V v = a + (b - a) * f - Y * (4 * sag * f * (1 - f));
                    Pipe(q, v, thickness, c, Cord, 5);
                    if (bulbs && i % 3 == 1)
                    {
                        Pipe(v, v - Y * .08f, .026f, Iron, Metal, 6);
                        Pipe(v - Y * .08f, v - Y * .158f, .043f, Warm * 2.6f, Glow, 8, .78f);
                    }
                    q = v;
                }
            }
            void Crate(V p, float size)
            {
                const V c = Pine * Random(.58f, 1.26f);
                Box(p + Y * (.37f * size), V{.95f, .71f, .91f} * size, c * .57f, Boards);
                for (float side : {-1.f, 1.f})
                {
                    for (int i = 0; i < 4; i++)
                        Box(p + V{0, .095f + .18f * i, .47f * side} * size, V{.96f, .171f, .035f} * size,
                            c * Random(.8f, 1.1f), Boards);
                    for (float u : {-.425f, .425f})
                    {
                        Box(p + V{u, .37f, .50f * side} * size, V{.078f, .74f, .042f} * size, c * 1.3f, Upright);
                        for (float v : {.07f, .67f})
                            Box(p + V{u, v, .524f * side} * size, V{.018f, .018f, .01f} * size, Iron);
                    }
                    Timber(p + V{0, .37f, .501f * side} * size, V{.762f, .627f, 0} * size, V{-.059f, .072f, 0} * size,
                           Z * (.04f * size), c, Boards);
                }
            }
            void Drum(V p, V color)
            {
                Pipe(p, p + Y * .88f, .30f, color, Paint, 23);
                for (float h : {.03f, .29f, .59f, .86f})
                    Pipe(p + Y * (h - .014f), p + Y * (h + .014f), .31f, Iron, Metal, 23);
                Pipe(p + V{.16f, .88f, .02f}, p + V{.16f, .901f, .02f}, .047f, Iron);
                for (float h : {.39f, .46f})
                    Pipe(p + Y * h, p + Y * (h + .034f), .302f, Cream * .67f, Paint, 23);
                Pipe(p + Y * .876f, p + Y * .888f, .259f, color * .54f, Paint, 23);
            }
            void Sconce(float x)
            {
                Box(V{x, 2.57f, .17f}, V{.16f, .4f, .12f}, Iron);
                Pipe(V{x, 2.75f, .2f}, V{x, 2.75f, .58f}, .029f, Iron);
                Pipe(V{x, 2.46f, .58f}, V{x, 2.79f, .58f}, .035f, Copper);
                Pipe(V{x, 2.42f, .58f}, V{x, 2.57f, .58f}, .235f, Iron, Metal, 24, .24f);
                Pipe(V{x, 2.398f, .58f}, V{x, 2.421f, .58f}, .243f, Copper, Metal, 24);
                Pipe(V{x, 2.213f, .58f}, V{x, 2.396f, .58f}, .079f, Warm * 2.44f, Glow, 14);
                Pipe(V{x, 2.19f, .58f}, V{x, 2.213f, .58f}, .1f, Iron, Metal, 14);
                for (int i = 0; i < 8; i++)
                {
                    const V top{x + .105f * std::cos(i * Tau / 8), 2.395f, .58f + .105f * std::sin(i * Tau / 8)};
                    Pipe(top - Y * .19f, top, .006f, Iron, Metal, 4);
                }
            }

            // Raised enamel lettering, cut from one set of five-row stencils.
            void Plate()
            {
                Box(V{0, 3.056f, .16f}, V{2.5f, .49f, .096f}, Iron);
                Box(V{0, 3.056f, .213f}, V{2.41f, .418f, .017f}, Cream, Paint);
                Box(V{0, 3.056f, .226f}, V{2.377f, .386f, .006f}, Teal * .45f, Paint);
                constexpr std::string_view stencil[] = {"111101111100100", "111010010010111", "111100110100111",
                                                        "110101110101101", "000000000000000", "111101101101111",
                                                        "111001010010010"};
                for (int letter = 0; letter < 7; letter++)
                    for (int p = 0; p < 15; p++)
                        if (stencil[letter][p] == '1')
                            Box(V{(letter - 3) * .295f + (p % 3 - 1) * .059f, 3.056f + (2 - p / 3) * .059f, .233f},
                                V{.059f, .059f, .01f}, Cream * 1.8f, Paint);
            }
            void Workshop()
            {
                // Door opening [-.96, .96]. The panel slides inside the facade.
                for (float s : {-1.f, 1.f})
                {
                    Box(V{4.12f * s, 1.87f, -3.18f}, V{.24f, 3.74f, 6.36f}, Teal, Upright);
                    for (int i = 0; i <= 7; i++)
                        Box(V{3.962f * s, 1.785f, -.1f - i * .87f}, V{.09f, 3.57f, .073f}, Pine * .58f, Upright);
                    Box(V{2.56f * s, .48f, 0}, V{3.2f, .96f, .20f}, Teal, Upright);
                    Box(V{2.56f * s, 3.10f, 0}, V{3.2f, 1.20f, .2f}, Teal, Upright);
                    Box(V{1.22f * s, 1.735f, 0}, V{.52f, 1.55f, .2f}, Teal, Upright);
                    Box(V{3.82f * s, 1.735f, 0}, V{.68f, 1.55f, .2f}, Teal, Upright);
                    for (int i = 0; i < 19; ++i)
                    {
                        const float x = s * (1.f + i * .17f);
                        for (float y : {.48f, 3.08f})
                            Box(V{x, y, .11f}, V{.024f, y < 1 ? .96f : 1.168f, .023f}, Teal * .82f, Upright);
                    }
                    for (float x : {.99f, 3.992f})
                        Box(V{x * s, 1.77f, .133f}, V{.135f, 3.54f, .115f}, Teal * .58f, Upright);
                    // Cast iron window frames.
                    for (int i = 0; i <= 5; ++i)
                        Box(V{s * (1.48f + i * .4f), 1.73f, .057f}, V{i == 0 || i == 5 ? .117f : .038f, 1.59f, .165f},
                            Iron);
                    for (int i = 0; i <= 3; i++)
                        Box(V{s * 2.48f, .96f + i * .515f, .06f}, V{2.124f, i == 0 || i == 3 ? .103f : .04f, .177f},
                            Iron);
                    Box(V{2.48f * s, .894f, .145f}, V{2.205f, .087f, .25f}, Copper);
                    Pipe(V{s * 3.858f, 0, .259f}, V{s * 3.858f, 3.64f, .259f}, .066f, Copper, Metal, 15);
                    for (float y : {.27f, 1.14f, 2.1f, 3.2f})
                        Pipe(V{s * 3.858f, y, .259f}, V{s * 3.858f, y + .043f, .259f}, .079f, Iron);
                    const auto lamp = Start();
                    Sconce(1.218f * s);
                    PlaceLamp(lamp, s < 0 ? 2 : 3, V{1.218f * s, 2.278f, .58f}, 5.44f);
                    Timber(V{s * 2.24f, 4.217f, -3.12f}, V{4.48f, -1.34f * s, 0}, V{.038f * s, .13f, 0}, V{0, 0, 7.56f},
                           Rust * .59f, Roof);
                    for (int i = 1; i <= 26; i++)
                        Box(V{s * i * .169f, 4.971f - i * .0505f, -3.12f}, V{.03f, .046f, 7.56f}, Iron);
                    Face(V{0, 3.6f, .027f}, V{4.22f * s, 3.6f, .027f}, V{0, 4.91f, .027f}, V{0, 4.91f, .027f}, Teal,
                         Upright);
                    Timber(V{2.216f * s, 4.161f, .682f}, V{4.45f, -1.34f * s, 0}, V{.05f * s, .16f, 0}, V{0, 0, .1f},
                           Pine * .55f, Boards);
                    for (int i = 0; i <= 4; i++)
                    {
                        const float z = -i * 1.52f;
                        Timber(V{2 * s, 4.06f, z}, V{4.02f, -1.22f * s, 0}, V{.044f * s, .143f, 0}, V{0, 0, .16f},
                               Pine * .75f);
                        if (s > 0)
                            Box(V{0, 3.477f, z}, V{8.08f, .156f, .18f}, Pine * .63f, Boards);
                    }
                }
                Box(V{0, 3.082f, 0}, V{1.92f, 1.185f, .228f}, Teal, Upright);
                Box(V{0, 2.58f, .113f}, V{2.1f, .152f, .10f}, Iron);
                Plate();
                Box(V{0, 1.89f, -6.47f}, V{8.48f, 3.78f, .24f}, Pine * .83f, Upright);
                Face(V{-4.f, 3.7f, -6.43f}, V{4.f, 3.7f, -6.43f}, V{0, 4.95f, -6.43f}, V{0, 4.95f, -6.43f}, Pine,
                     Upright);
                Box(V{0, -.055f, -3.21f}, V{8.35f, .11f, 6.42f}, V{.161f, .102f, .069f}, Deck);
                motion = 1;
                Box(V{0, 1.25f, -.175f}, V{2, 2.5f, .09f}, Rust, Upright);
                for (int i = -5; i <= 5; ++i)
                    Box(V{.18f * i, 1.25f, -.123f}, V{.022f, 2.45f, .019f}, Rust * .58f, Upright);
                for (float s : {-1.f, 1.f})
                {
                    for (float y : {.17f, 2.32f})
                        Box(V{0, y, -.176f + s * .077f}, V{1.988f, .132f, .028f}, Rust * .72f, Boards);
                    Timber(V{0, 1.245f, -.176f + s * .077f}, V{1.845f, 2.035f, 0}, V{-.097f, .088f, 0}, V{0, 0, .041f},
                           Rust * .75f);
                    Pipe(V{.82f, .91f, -.174f + s * .14f}, V{.82f, 1.25f, -.174f + s * .14f}, .023f, Copper);
                    for (float y : {.94f, 1.22f})
                        Box(V{.82f, y, -.176f + s * .105f}, V{.037f, .04f, .114f}, Iron);
                }
                motion = 0;
            }

            void Room()
            {
                // Moving pendant is articulated in both camera and reflected passes.
                const auto lamp = Start();
                motion = 2;
                Pipe(V{0, 2.77f, -3.56f}, V{0, 4.78f, -3.56f}, .018f, Iron, Cord);
                Pipe(V{0, 2.72f, -3.56f}, V{0, 2.925f, -3.56f}, .085f, Iron);
                Pipe(V{0, 2.51f, -3.56f}, V{0, 2.79f, -3.56f}, .435f, V{.095f, .198f, .163f}, Paint, 32, .22f);
                Pipe(V{0, 2.49f, -3.56f}, V{0, 2.53f, -3.56f}, .441f, Copper, Metal, 32);
                Pipe(V{0, 2.355f, -3.56f}, V{0, 2.494f, -3.56f}, .106f, Warm * 6.f, Glow, 16);
                motion = 0;
                PlaceLamp(lamp, 1, V{0, 2.4f, -3.56f}, 14.79f);
                // Bench, worn legs, plan and brass ruler.
                const auto bench = Start();
                Box(V{0, .912f, -3.65f}, V{3.29f, .126f, 1.083f}, Pine, Boards);
                Box(V{0, .742f, -3.65f}, V{3.09f, .23f, .946f}, Pine * .71f, Boards);
                for (float x : {-1.42f, 1.42f})
                    for (float z : {-3.277f, -4.025f})
                        Box(V{x, .35f, z}, V{.142f, .70f, .142f}, Pine * .67f, Upright);
                for (int i = -1; i <= 1; i++)
                {
                    const float x = i * .984f;
                    Box(V{x, .747f, -3.159f}, V{.945f, .181f, .064f}, Pine * .92f, Boards);
                    Box(V{x, .755f, -3.108f}, V{.17f, .039f, .059f}, Iron);
                }
                Box(V{-.26f, .978f, -3.67f}, V{1.25f, .004f, .717f}, Cream);
                for (int i = 0; i < 8; i++)
                    Box(V{-.26f, .981f, -3.88f + i * .059f}, V{.97f, .001f, .003f}, Teal);
                Timber(V{-.142f, .987f, -3.47f}, V{.941f, 0, .142f}, V{0, .012f, 0}, V{-.007f, 0, .039f}, Copper,
                       Metal);
                for (float x : {-1.31f, -1.068f, .95f, 1.33f})
                {
                    const float h = Random(.19f, .35f);
                    Pipe(V{x, .975f, -3.74f}, V{x, .975f + h, -3.74f}, .105f, Teal, Paint, 14);
                    Pipe(V{x, .97f + h, -3.74f}, V{x, .997f + h, -3.74f}, .11f, Iron, Metal, 14);
                    Pipe(V{x, 1.009f, -3.74f}, V{x, 1.086f, -3.74f}, .106f, Cream, Paint, 14);
                }
                Place(bench, 11, V{0, .91f, -3.65f});
                const auto rack = Start();
                // Back wall rack and pegboard.
                Box(V{0, 1.82f, -6.29f}, V{2.838f, 2.13f, .106f}, Pine * .64f, Boards);
                Box(V{0, 2.823f, -6.12f}, V{2.48f, .119f, .33f}, Iron);
                Box(V{0, 2.752f, -6.019f}, V{2.21f, .031f, .058f}, Warm * .85f, Glow);
                for (int j = 0; j < 9; j++)
                {
                    const float x = -1.145f + j * .278f, h = Random(.35f, .83f);
                    Pipe(V{x, 2.265f - h, -6.19f}, V{x, 2.265f, -6.19f}, .029f, Pine * 1.32f, Upright);
                    Box(V{x, 2.24f, -6.19f}, V{.177f, .086f, .073f}, Iron);
                    Pipe(V{x, 2.28f - h, -6.19f}, V{x, 2.45f - h, -6.19f}, .035f, j % 2 ? Rust : Teal);
                }
                Place(rack, 12, V{0, 1.82f, -6.29f});
                for (float s : {-1.f, 1.f})
                {
                    for (float x : {1.64f, 3.664f})
                        Box(V{x * s, 1.498f, -5.796f}, V{.08f, 2.996f, .08f}, Iron);
                    for (int j = 0; j < 5; j++)
                    {
                        const float h = .142f + j * .573f;
                        Box(V{2.656f * s, h, -6.007f}, V{2.176f, .077f, .582f}, Pine, Boards);
                        for (int i = 0; i < 6; i++)
                        {
                            const V p{(1.88f + i * .287f) * s, h + .039f, -5.971f};
                            const float r = Random(.086f, .133f), k = Random(.157f, .42f);
                            Pipe(p, p + Y * k, r, i % 3 == 0 ? Cream : i % 3 == 1 ? Teal : Rust, Paint, 12);
                            Pipe(p + Y * k, p + Y * (k + .024f), r + .004f, Iron, Metal, 12);
                            Pipe(p + Y * .05f, p + Y * .105f, r + .002f, Cream * .6f, Paint, 12);
                        }
                    }
                    Box(V{3.568f * s, .775f, -2.698f}, V{.717f, .104f, 5.071f}, Pine, Boards);
                    for (int i = 0; i < 4; i++)
                    {
                        const float z = -.63f - i * 1.395f;
                        Box(V{3.363f * s, .365f, z}, V{.092f, .73f, .12f}, Iron);
                        Crate(V{3.566f * s, .828f, z}, .654f);
                    }
                    Pipe(V{3.49f * s, 3.119f, -.5f}, V{3.49f * s, 3.119f, -5.971f}, .064f, Copper);
                }
                const auto drums = Start();
                Drum(V{-2.51f, 0, -2.541f}, Rust);
                Drum(V{-2.62f, 0, -3.218f}, Teal);
                Place(drums, 13, V{-2.565f, .44f, -2.8795f});
                const auto boxes = Start();
                Crate(V{2.488f, 0, -4.331f}, .89f);
                Crate(V{2.45f, .659f, -4.334f}, .753f);
                Place(boxes, 14, V{2.47f, .65f, -4.332f});
                // Tools hanging in silhouette close to the side windows.
                for (int i = 0; i < 5; i++)
                {
                    Ring(V{-3.834f + i * .049f, 1.914f, -2.163f}, .41f + i * .003f, .023f, Rope * .81f, false, true);
                    Ring(V{3.834f - i * .049f, 1.848f, -2.461f}, .39f - i * .002f, .023f, Iron, false, true);
                }
                for (float s : {-1.f, 1.f})
                {
                    Pipe(V{s * 3.536f, 2.303f, -2.216f}, V{s * 3.987f, 2.303f, -2.216f}, .041f, Iron);
                    Pipe(V{s * 3.591f, 2.273f, -2.216f}, V{s * 3.591f, 2.386f, -2.216f}, .041f, Iron);
                    for (int i = 0; i < 3; i++)
                    {
                        const float z = -2.016f * i - 1;
                        Pipe(V{s * 3.833f, 1.024f, z}, V{s * 3.75f, 3.051f, z + .215f}, .034f, Copper);
                    }
                }
                const auto paper = Start();
                for (int j = 0; j < 2; j++)
                {
                    const V a{-.726f, 1.014f, -3.986f - j * .079f};
                    Pipe(a, a + X * .889f, .039f, Cream, Matte, 16);
                    Pipe(a + X * .889f, a + X * .892f, .021f, Pine, Matte, 16);
                }
                Place(paper, 11, V{0, .91f, -3.65f});
                const auto clock = Start();
                // Wall clock.
                Pipe(V{0, 3.16f, -6.37f}, V{0, 3.16f, -6.237f}, .294f, Iron, Metal, 32);
                Pipe(V{0, 3.16f, -6.24f}, V{0, 3.16f, -6.213f}, .26f, Cream, Paint, 32);
                for (int i = 0; i < 12; i++)
                    Box(V{.22f * std::cos(Tau * i / 12), 3.16f + .22f * std::sin(Tau * i / 12), -6.208f},
                        V{.022f, .022f, .015f}, Iron);
                for (auto p : {V{-.112f, 3.225f, -6.195f}, V{.084f, 3.342f, -6.195f}})
                    Pipe(V{0, 3.16f, -6.195f}, p, .012f, Iron);
                Place(clock, 15, V{0, 3.16f, -6.25f});
            }

            void House(float x, float z, float w, float h, bool front)
            {
                const float s = front ? 1.f : -1.f;
                const V wall = Random() > .47f ? V{.43f, .253f, .117f} : V{.278f, .301f, .291f};
                Box(V{x, h * .5f - .5f, z - s * 2.995f}, V{w, h + 1, 5.99f}, wall * Random(.58f, 1.18f), Plaster);
                const float peak = Random(.69f, 1.47f);
                for (float side : {-1.f, 1.f})
                {
                    Pipe(V{x + (w * .5f - .092f) * side, 0, z + s * .118f},
                         V{x + (w * .5f - .092f) * side, h, z + s * .118f}, .047f, Iron, Metal, 6);
                    Timber(V{x + w * side * .25f, h + peak * .5f, z - s * 3}, V{w * .5f + .24f, -peak * side, 0},
                           V{.03f * side, .152f, 0}, Z * 6.452f, Rust * .56f, Roof);
                    Face(V{x - w * .5f * side, h, z}, V{x, h, z}, V{x, h + peak, z}, V{x, h + peak, z}, wall, Plaster);
                }
                Box(V{x, h - .132f, z}, V{w, .073f, .269f}, wall * .659f, Stone);
                Box(V{x, .253f, z}, V{w, .518f, .203f}, wall * .494f, Stone);
                Box(V{x + w * .31f, h + .607f, z - s * 1.636f}, V{.49f, 1.97f, .492f}, wall * .69f, Plaster);
                Box(V{x + w * .31f, h + 1.6f, z - s * 1.636f}, V{.648f, .18f, .625f}, Iron);
                const int count = std::max(2, int(w / 1.53f));
                for (int i = 0; i < count; i++)
                {
                    const float left = x + w * ((i + .5f) / count - .5f);
                    for (float y = 1.47f; y < h - .5f; y += 2.38f)
                    {
                        const V p{left, y, z};
                        Box(p, V{.893f, 1.367f, .073f}, Iron);
                        const bool lit = Random() > .46f;
                        Panel(p + Z * (.049f * s), X * .38f, Y * .606f, lit ? Warm * Random(.047f, .24f) : Teal * .57f,
                              lit ? Curtain : Matte);
                        Box(p + Z * (.055f * s), V{.86f, .055f, .041f}, Iron);
                        Box(p + Z * (.055f * s), V{.045f, 1.42f, .041f}, Iron);
                        Box(p + V{0, -.728f, s * .095f}, V{.995f, .098f, .327f}, Cream * .73f, Stone);
                        if (front || h < 8)
                            for (float side : {-1.f, 1.f})
                                Box(p + V{side * .583f, 0, .12f * s}, V{.274f, 1.32f, .048f}, Teal * .59f, Upright);
                        if (y > 3 && i == 1)
                        {
                            Box(p + V{0, -.741f, s * .37f}, V{1.626f, .106f, .776f}, Cream * .617f, Stone);
                            Box(p + V{0, -.048f, s * .725f}, V{1.601f, .037f, .031f}, Iron);
                            for (int j = -4; j <= 4; j++)
                                Box(p + V{j * .193f, -.384f, s * .725f}, V{.021f, .681f, .026f}, Iron);
                        }
                    }
                }
            }
            void Shore()
            {
                for (float s : {-1.f, 1.f})
                {
                    for (int i = 0; i < 6; i++)
                        House(s * (7.3f + i * 5.673f), Random(-1.6f, -.5f), 5.58f, Random(4.61f, 9.1f), true);
                    for (float x : {4.5f, 14.f, 26.f})
                    {
                        const V p{x * s, 0, 5.86f};
                        Pipe(p, p + Y * .32f, .217f, Iron);
                        Pipe(p, p + Y * 4.169f, .065f, Iron);
                        Pipe(p + Y * 3.48f, p + Y * 3.88f, .195f, Warm, Glow, 8, .694f);
                        Pipe(p + Y * 3.88f, p + Y * 4.073f, .259f, Iron, Metal, 8, .19f);
                        for (int k = 0; k < 4; k++)
                        {
                            const float a = Tau * k / 4;
                            auto q = p + V{.17f * std::cos(a), 3.48f, .17f * std::sin(a)};
                            Pipe(q, q + Y * .425f, .018f, Iron);
                        }
                    }
                    for (int j = 0; j < 8; j++)
                    {
                        const V p{(1.f + 3.99f * j) * s, -1.15f, 6.258f};
                        Pipe(p, p + Y * 1.79f, .166f, Pine * .47f, Upright, 15);
                        for (float y : {1.1f, 1.55f, 1.61f, 1.72f})
                            Pipe(p + Y * y, p + Y * (y + .038f), .174f, y < 1.6f ? Iron : Rope, Metal, 15);
                        if (j < 7)
                            Line(p + Y * 1.61f, p + Y * 1.61f + X * (3.99f * s), .335f, .029f, Rope);
                    }
                    for (int j = 0; j < 11; j++)
                    {
                        const float x = s * (9.76f + j * 5.5f);
                        House(x, Random(43.f, 44.f), 5.442f, Random(3.05f, 9.11f), false);
                        House(x + 2, Random(52.f, 58.f), 5.783f, Random(7.74f, 14.7f), false);
                        Pipe(V{x, -.89f, 40.5f}, V{x, 2.9f, 40.5f}, .079f, Iron);
                        Pipe(V{x, 2.9f, 40.5f}, V{x, 3.27f, 40.5f}, .17f, Warm * 2.6f, Glow);
                    }
                    Box(V{s * 35.f, -.62f, 54}, V{56, 1.56f, 28}, V{.224f, .219f, .2f}, Stone);
                }
                // Lighthouse beyond the harbor mouth.
                Pipe(V{-7, -2, 44}, V{-7, .64f, 44}, 4.75f, Iron, Stone, 13, .629f);
                Pipe(V{-7, 0, 44}, V{-7, 13, 44}, 2.07f, Cream, Plaster, 24, .596f);
                Pipe(V{-7, 6, 44}, V{-7, 8.35f, 44}, 1.7f, Rust, Plaster, 24, .913f);
                Pipe(V{-7, 12.91f, 44}, V{-7, 13.43f, 44}, 1.861f, Iron, Metal, 24);
                Pipe(V{-7, 13.43f, 44}, V{-7, 15.1f, 44}, 1.02f, Warm * 3.f, Glow, 12);
                Pipe(V{-7, 15.1f, 44}, V{-7, 16.387f, 44}, 1.439f, Iron, Metal, 12, .05f);
                for (int i = 0; i < 10; i++)
                {
                    const V q{-7.f + 1.016f * std::cos(i * Tau / 10), 13.43f, 44.f + 1.016f * std::sin(i * Tau / 10)};
                    Pipe(q, q + Y * 1.721f, .057f, Iron);
                    auto rim = [](int j) {
                        return V{-7.f + 1.785f * std::cos(j * Tau / 10), 14.24f,
                                 44.f + 1.785f * std::sin(j * Tau / 10)};
                    };
                    Pipe(rim(i), rim(i + 1), .033f, Iron, Metal, 5);
                    Pipe(rim(i) - Y * .985f, rim(i), .034f, Iron, Metal, 5);
                }
                for (float y : {2.2f, 4.637f, 9.725f, 11.459f})
                {
                    V p{-7, y, 44.f - 2.07f + .064f * y};
                    Box(p, V{.433f, .811f, .213f}, Iron);
                    Box(p - Z * .112f, V{.347f, .721f, .014f}, y > 9 ? Warm * .29f : Teal, y > 9 ? Glow : Matte);
                }
                for (int ring = 0; ring < 3; ring++)
                {
                    constexpr int resolution = 2048;
                    const float r = 98.f + ring * 113.f;
                    const auto point = [&](int i) {
                        float t = (i % resolution) * Tau / resolution;
                        float h = r * (.062f + .045f * ring + .028f * std::sin(7 * t + ring * 3.f) +
                                       .021f * std::sin(13 * t + ring * 1.3f) + .008f * std::cos(67 * t + ring) +
                                       .003f * std::cos(136 * t + ring) + Random(-.0029f, .0029f));
                        return V{r * std::sin(t), h, r * std::cos(t)};
                    };
                    V start = point(0), last = start;
                    for (int i = 1; i <= resolution; i++)
                    {
                        const V p = i == resolution ? start : point(i);
                        Face(last, p, V{p.X(), -3, p.Z()}, V{last.X(), -3, last.Z()}, V{.071f, .098f, .135f}, Ridge);
                        last = p;
                    }
                }
            }
            void Ring(V p, float radius, float width, V c, bool marker, bool side = false)
            {
                for (int j = 0; j < 20; j++)
                {
                    auto rim = [&](int i) {
                        return p + ((side ? Z : X) * std::cos(i * Tau / 20) + Y * std::sin(i * Tau / 20)) * radius;
                    };
                    Pipe(rim(j), rim(j + 1), width, (marker && j % 5 == 1) ? Cream : c, Cord, 6);
                }
            }
            void Cutter(float x, float z, V tint, unsigned id, float k, float angle)
            {
                const auto boat = Start();
                const auto first = vertices.size();
                motion = id;
                const V p{x, -.812f, z};
                auto Hull = [&](float a, float b, float y) {
                    const float r = .16f + .84f * std::sqrt(std::max(0.f, 1 - a * a));
                    return p + V{a * 2.684f, y + a * a * .269f, b * r * (.872f + y * .244f)} * k;
                };
                for (float s : {-1.f, 1.f})
                {
                    for (int i = 0; i < 16; ++i)
                    {
                        const float a = i * .125f - 1, b = a + .125f;
                        float low = -.415f;
                        for (float high : {.05f, .148f, .678f, .748f})
                        {
                            Face(Hull(a, s, low), Hull(b, s, low), Hull(b, s, high), Hull(a, s, high),
                                 high < .06f  ? Iron
                                 : high < .2f ? Cream
                                 : high < .7f ? tint
                                              : Iron,
                                 Paint);
                            low = high;
                        }
                        Face(Hull(a, s, .69f), Hull(b, s, .69f), Hull(b, 0, .69f), Hull(a, 0, .69f), Pine, Boards);
                    }
                    Face(Hull(s, -1, -.402f), Hull(s, 1, -.402f), Hull(s, 1, .738f), Hull(s, -1, .738f), tint, Paint);
                    for (int i = 0; i < 4; i++)
                    {
                        const V q = Hull(-.62f + i * .4f, s, .538f);
                        if (id < 6)
                        {
                            Ring(q + Z * (s * .064f * k), .148f * k, .054f * k, Iron * .37f, false);
                            Pipe(q + Z * (s * .064f * k) + Y * (.12f * k), q + Y * (.354f * k), .014f * k, Rope, Cord,
                                 5);
                        }
                        else
                            Pipe(q - Z * (s * .021f * k), q + Z * (s * .039f * k), .182f * k, Iron, Metal, 15);
                    }
                    for (int i = 0; i < 8; i++)
                    {
                        const float a = i * .25f - 1;
                        auto rail = [&](float t) { return Hull(t, s, .754f) + Y * (.41f * k); };
                        Pipe(Hull(a, s, .741f), rail(a), .018f * k, Iron, Metal, 5);
                        Pipe(rail(a), rail(a + .25f), .018f * k, Iron, Metal, 5);
                    }
                }
                Box(p + V{.421f, 1.043f, 0} * k, V{1.89f, .806f, 1.394f} * k, Cream, Paint);
                Box(p + V{.421f, 1.651f, 0} * k, V{1.728f, .486f, 1.268f} * k, id % 2 ? Warm * .122f : Teal * .624f,
                    id % 2 ? Cabin : Paint);
                for (float s : {-1.f, 1.f})
                {
                    Box(p + V{.421f, 1.411f, .643f * s} * k, V{1.821f, .054f, .071f} * k, Iron);
                    Box(p + V{.421f, 1.815f, .643f * s} * k, V{1.821f, .042f, .071f} * k, Iron);
                    Box(p + V{.421f, 1.226f, .71f * s} * k, V{1.915f, .086f, .056f} * k, tint, Paint);
                    Box(p + V{.421f, 1.071f, .71f * s} * k, V{1.915f, .026f, .056f} * k, tint, Paint);
                    Box(p + V{.421f + .862f * s, 1.634f, 0} * k, V{.065f, .52f, .055f} * k, Iron);
                    Pipe(p + V{-.17f, 1.94f, s * .522f} * k, p + V{-.17f, 2.1f, s * .522f} * k, .068f * k,
                         s > 0 ? V{.09f, 3.389f, .227f} : V{6.667f, .08f, .013f}, Glow, 9);
                    if (id < 6)
                        Ring(p + V{.299f, 1.133f, s * .761f} * k, .181f * k, .056f * k, Rust * 1.35f, true);
                    for (int j = 0; j < 3; j++)
                        Pipe(p + V{-.181f + j * .537f, 1.394f, .327f * s} * k,
                             p + V{-.181f + j * .537f, 1.736f, .327f * s} * k, .008f * k, Iron);
                }
                Pipe(p + V{.755f, 1.964f, .13f} * k, p + V{.755f, 2.33f, .13f} * k, .11f * k, Iron);
                Box(p + V{.755f, 2.374f, .13f} * k, V{.911f, .071f, .104f} * k, Cream);
                Pipe(p + V{1.183f, 1.966f, .43f} * k, p + V{1.216f, 3.793f, .43f} * k, .014f * k, Iron);
                for (float a : {-.416f, .115f, .631f, 1.267f})
                    for (float b : {-.624f, .624f})
                        Box(p + V{a, 1.65f, b} * k, V{.044f, .544f, .055f} * k, Iron);
                Box(p + V{.421f, 1.928f, 0} * k, V{1.925f, .119f, 1.43f} * k, tint, Paint);
                const V mast = p + V{-.815f, 0, 0} * k;
                const V tip = mast + Y * (Random(4.f, 6.92f) * k);
                Pipe(mast, tip, .037f * k, Iron);
                Pipe(tip, tip + Y * (.109f * k), .066f * k, id % 2 ? Warm * 1.7f : Ice, Glow);
                Pipe(tip - Y * k - X * k, tip - Y * k + X * k, .026f * k, Iron);
                for (float a : {-1.f, 1.f})
                    Line(tip - Y * .35f, Hull(a, 0, .811f), .168f, .012f * k, Iron);
                for (auto i = first; i < vertices.size(); i++)
                {
                    auto& pos = vertices[i].positionMotion;
                    auto& n = vertices[i].normalMaterial;
                    auto turn = [&](float& a, float& b) {
                        const float rotated = a * std::cos(angle) - b * std::sin(angle);
                        b = a * std::sin(angle) + b * std::cos(angle);
                        a = rotated;
                    };
                    pos[0] -= x;
                    pos[2] -= z;
                    turn(pos[0], pos[2]);
                    pos[0] += x;
                    pos[2] += z;
                    turn(n[0], n[2]);
                }
                if (id <= 5) Place(boat, id + 15, p);
                motion = 0;
            }
            void BuildAll()
            {
                // Front-to-back on the main view. Reflection passes exclude wet planes and glass.
                Workshop();
                Room();
                for (float s : {-1.f, 1.f})
                {
                    const auto stack = Start();
                    Crate(V{s * 3.43f, 0, .864f}, .985f);
                    Crate(V{s * 3.38f, .729f, .825f}, .784f);
                    Drum(V{s * 2.365f, 0, .653f}, s > 0 ? Teal : Rust);
                    Drum(V{s * 2.989f, 0, 1.71f}, Teal * .8f);
                    Place(stack, s < 0 ? 16 : 17, V{s * 2.965f, .6f, 1.13f});
                    Line(V{s * 4.5f, 3.489f, 5.86f}, V{s * 3.99f, 3.754f, .38f}, .693f, .017f, Iron, true);
                    Line(V{s * 4.5f, 3.44f, 5.86f}, V{s * 14.f, 3.44f, 5.86f}, .665f, .017f, Iron, true);
                    Line(V{s * 4.5f, 3.513f, 5.86f}, V{s * 14.1f, 5.01f, -1}, .74f, .019f, Iron);
                    Line(V{s * 8.46f, 3.788f, -.61f}, V{s * 17.532f, 3.495f, 5.86f}, .783f, .016f, Iron, true);
                }
                Line(V{-4.5f, 3.45f, 5.86f}, V{4.5f, 3.45f, 5.86f}, .586f, .017f, Iron, true);
                Box(V{0, -1.08f, 1.22f}, V{76, 2.138f, 9.733f}, V{.138f, .146f, .158f}, Stone);
                for (int j = -39; j <= 39; j++)
                    Box(V{.82f * j, .01f, 5.823f}, V{.806f, .128f, .554f}, V{.214f, .213f, .187f}, Stone);
                Cutter(6.97f, 10.713f, Rust, 3, 1.12f, -.21f);
                Cutter(-6.43f, 10.216f, Teal, 4, 1.264f, .316f);
                Cutter(1.412f, 18.314f, V{.067f, .171f, .356f}, 5, 1.31f, -.49f);
                for (unsigned j = 0; j < 14; j++)
                {
                    const float k = Random(.68f, .904f), heading = Random(-1.16f, 1.26f);
                    Cutter(-39 + 5.539f * j, Random(29, 37), j % 2 ? Rust : Teal, 6 + j, k, heading);
                }
                Shore();
                opaque = unsigned(indices.size());
                Panel(V{0, 0, 3.04f}, X * 37.97f, Z * 3.04f, V{.177f, .175f, .161f}, Jetty);
                Panel(V{0, -.82f, 0}, X * 153.f, Z * 153.f, V{.03f, .061f, .063f}, Sea);
                surfaces = unsigned(indices.size());
                for (float s : {-1.f, 1.f})
                    Panel(V{2.48f * s, 1.735f, .048f}, X * 1.f, Y * .779f, Teal, Glass);
            }
        };
    } // namespace
    void Illuminate(Pose& pose, Lights lights, const Snapshot& snapshot)
    {
        pose.workshop = true;
        pose.workshopBench = {};
        for (const auto& item : snapshot.objects)
            if (item.id == 11)
                pose.workshopBench = {float(item.current(0, 3)), float(item.current(1, 3)) + .11f,
                                      float(item.current(2, 3)), 1};
        pose.pendant = pose.left = pose.right = {};
        pose.pendantShadow = false;
        for (const auto& lamp : lights)
        {
            if (lamp.id > 3) continue;
            const auto& p = lamp.position;
            const auto& c = lamp.color;
            const auto power = lamp.enabled ? lamp.intensity : 0.f;
            auto& target = lamp.id == 1 ? pose.pendant : lamp.id == 2 ? pose.left : pose.right;
            target = {{p[0], p[1], p[2], lamp.radius}, {c[0] * power, c[1] * power, c[2] * power, lamp.range}};
            if (lamp.id == 1) pose.pendantShadow = lamp.shadow;
        }
    }

    auto Build(const Snapshot& snapshot, Lights lights) -> Model
    {
        Builder b(snapshot, lights);
        b.BuildAll();
        return std::move(static_cast<Model&>(b));
    }
} // namespace Quay

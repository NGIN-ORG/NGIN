#include "Grove.hpp"

#include <algorithm>
#include <limits>

namespace Forest
{
    auto Trail(float z) -> float
    {
        return 1.65f * std::sin(.27f * z) + 1.7f * std::sin(.14f * z + .55f);
    }

    namespace
    {
        constexpr Vec3 Up{0, 1, 0};
        constexpr float Tau = 6.28318530718f;
        constexpr float BlockSize = 2.f / 3.f;
        constexpr int SeaLevel = 12;
        enum Material : unsigned { Soil, Bark, Leaf, Grass, Stone, Flower, Path, Voxel };

        auto Hash(unsigned x) -> unsigned
        {
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            return x ^ (x >> 16);
        }

        // Separate random streams keep terrain, tree placement and ground cover independent.
        struct Random
        {
            unsigned seed;
            auto Next(float low = 0.f, float high = 1.f) -> float
            {
                return low + (high - low) * (float(Hash(seed++) >> 8) / 16777216.f);
            }
        };

        auto Radial(float angle) -> Vec3 { return {std::cos(angle), 0, std::sin(angle)}; }
        auto Color(unsigned rgb) -> Vec3
        {
            return Vec3{float(rgb >> 16), float((rgb >> 8) & 255), float(rgb & 255)} * (1.f / 255.f);
        }
        auto Mix(Vec3 a, Vec3 b, float t) -> Vec3 { return a + (b - a) * t; }
        auto Distance(float x, float z) -> float { return std::abs(x - Trail(z)); }
        auto HalfWidth(float z) -> float { return .98f + .19f * std::cos(z * .65f) + .09f * std::sin(z * 1.53f); }

        auto HeightAt(float x, float z) -> float
        {
            const float edge = std::clamp((Distance(x, z) - .8f) * .18f, 0.f, 1.f);
            const float hill = .62f * std::sin(.41f * x - .23f * z) + .57f * std::cos(.55f * z + .2f * x);
            const float ridge = .23f * std::max(0.f, std::max(std::abs(x), std::abs(z)) - 17.f);
            return .34f * std::cos(.28f * z) - .028f * z + .05f * std::sin(x * 1.2f + z * .68f)
                + edge * (.9f + hill + .16f * std::sin(1.7f * x + .59f * z) + .14f * std::cos(z * 1.8f)) + ridge;
        }

        // Barycentric sample of the same 50 cm triangles that the renderer receives.
        auto SurfaceAt(float x, float z) -> float
        {
            const float u = std::floor(x * 2) * .5f, v = std::floor(z * 2) * .5f;
            const float s = (x - u) * 2, t = (z - v) * 2;
            const float b = HeightAt(u + .5f, v), c = HeightAt(u, v + .5f);
            if (s + t <= 1.f)
                return (1.f - s - t) * HeightAt(u, v) + s * b + t * c;
            return (s + t - 1.f) * HeightAt(u + .5f, v + .5f) + (1.f - t) * b + (1.f - s) * c;
        }

        auto Base(float x, float z) -> Vec3 { return {x, SurfaceAt(x, z), z}; }

        struct Model
        {
            TriangleSink emit;
            void* context;

            void Tri(Vec3 a, Vec3 b, Vec3 c, Vec3 tint, Material surface) const
            {
                emit(context, a, b, c, tint, surface);
            }

            void Quad(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 tint, Material surface) const
            {
                Tri(a, b, c, tint, surface);
                Tri(a, c, d, tint, surface);
            }

            void Terrain() const
            {
                Random random{701};
                const auto face = [&](Vec3 a, Vec3 b, Vec3 c) {
                    const auto p = (a + b + c) * (1.f / 3.f);
                    const float verge = Distance(p.x, p.z) - HalfWidth(p.z) + random.Next(-.13f, .13f);
                    const float patch = .5f + .21f * std::cos(p.x * 2.4f + p.z) + .23f * std::sin(p.z * 1.63f - p.x);
                    const auto soil = Mix(Color(0x45633d), Color(0x92a84c), patch);
                    const auto sand = Mix(Color(0xaa7546), Color(0xdeb077), patch);
                    const auto tint = Mix(sand, soil, std::clamp(.5f + verge * 1.8f, 0.f, 1.f));
                    Tri(a, b, c, tint * random.Next(.93f, 1.04f), verge < 0.f ? Path : Soil);
                };
                for (int j = -64; j < 64; ++j)
                    for (int i = -64; i < 64; ++i)
                    {
                        const float x = .5f * i, z = .5f * j;
                        const Vec3 a{x, HeightAt(x, z), z}, b{x + .5f, HeightAt(x + .5f, z), z};
                        const Vec3 c{x, HeightAt(x, z + .5f), z + .5f}, d{x + .5f, HeightAt(x + .5f, z + .5f), z + .5f};
                        face(a, c, b);
                        face(b, c, d);
                    }
            }

            // Tapered open-ended stem. A cut end can expose a ring of lighter heartwood.
            void Stem(Vec3 base, Vec3 top, float r0, float r1, Vec3 color, int sides,
                      bool cut = false, Material surface = Bark) const
            {
                const auto axis = Unit(top - base);
                const auto u = Unit(Cross(axis, std::abs(axis.y) > .9f ? Vec3{0, 0, 1} : Up));
                const auto v = Cross(u, axis);
                auto last = u;
                for (int i = 1; i <= sides; ++i)
                {
                    const auto angle = Tau * i / sides;
                    const auto next = i == sides ? u : u * std::cos(angle) + v * std::sin(angle);
                    const auto value = .88f + .12f * std::sin(i * 4.3f);
                    Quad(base + last * r0, top + last * r1, top + next * r1, base + next * r0, color * value, surface);
                    if (cut)
                    {
                        Quad(top + next * r1, top + last * r1, top + last * (.77f * r1), top + next * (.77f * r1),
                             Color(0xab7243), Bark);
                        Tri(top, top + next * (.77f * r1), top + last * (.77f * r1), Color(0xe5ae68), Bark);
                    }
                    last = next;
                }
            }

            // Two offset rings with independent radii give each rock or lobe a broken outline.
            void Clump(Random& rng, Vec3 center, Vec3 size, Vec3 tint, Material mat, int n) const
            {
                Vec3 rim[10], crown[10];
                const float start = rng.Next(0, Tau);
                for (int i = 0; i < n; ++i)
                {
                    const auto d = Radial(start + Tau * i / n);
                    const Vec3 offset{d.x * size.x, 0, d.z * size.z};
                    rim[i] = center + offset * rng.Next(.84f, 1.15f) - Up * (size.y * rng.Next(.06f, .46f));
                    crown[i] = center + offset * rng.Next(.51f, .92f) + Up * (size.y * rng.Next(.34f, .86f));
                }
                const auto tip = center + Up * size.y;
                for (int i = 0; i < n; ++i)
                {
                    const int j = (i + 1) % n;
                    const auto shade = tint * rng.Next(.86f, 1.04f);
                    Tri(center - Up * size.y, rim[i], rim[j], shade * .8f, mat);
                    Quad(rim[i], crown[i], crown[j], rim[j], shade, mat);
                    const bool moss = mat == Stone && size.y > .22f && rng.Next() > .36f;
                    Tri(tip, crown[j], crown[i], moss ? Color(0x91aa43) : tint, mat);
                }
            }

            void Spruce(Random& rng, Vec3 p, float h, float radius, int detail) const
            {
                const auto trunk = Color(0x684232) * rng.Next(.78f, 1.18f);
                const auto foliage = Mix(Color(0x18544e), Color(0x63914d), rng.Next());
                const auto tilt = Radial(rng.Next(0, Tau)) * (h * .04f);
                const auto top = p + Up * h + tilt;
                Stem(p - Up * .35f, top, radius, .022f, trunk, 4 + detail * 2);
                const int levels = 4 + 2 * detail;
                const float spread = rng.Next(.125f, .22f) * h;
                const float skirt = rng.Next(.19f, .43f);
                for (int k = 0; k < levels; ++k)
                {
                    const float t = float(k) / levels;
                    const auto root = Mix(p, top, skirt + (1.f - skirt) * t);
                    const float r = spread * (1.f - t * .82f);
                    const float gap = h * (1.f - skirt) / levels;
                    const auto base = root - Up * (gap * .13f);
                    const auto peak = k + 1 == levels ? top : root + Up * (gap * 1.77f);
                    const auto shade = foliage * (.74f + t * .48f);
                    const int n = 5 + detail;
                    const float angle = rng.Next(0, Tau);
                    for (int i = 0; i < n; ++i)
                    {
                        const auto d = Radial(angle + i * Tau / n);
                        const auto side = Cross(d, Up) * (r * .52f);
                        const auto outer = root + d * (r * rng.Next(.78f, 1.19f)) - Up * (r * rng.Next(.04f, .46f));
                        const auto mid = Mix(root, outer, .62f);
                        const auto left = mid - side, right = mid + side;
                        const auto value = shade * rng.Next(.84f, 1.08f);
                        Tri(peak, right, outer, value, Leaf);
                        Tri(peak, outer, left, value, Leaf);
                        if (!detail) continue;
                        Tri(base, left, outer, value * .66f, Leaf);
                        Tri(base, outer, right, value * .66f, Leaf);
                        if (detail == 2)
                        {
                            const auto low = outer - Up * .19f;
                            Tri(mid, low + side * .52f, left, value, Leaf);
                            Tri(mid, right, low - side * .46f, value, Leaf);
                        }
                    }
                }
            }

            void Broadleaf(Random& rng, Vec3 p, float h, float radius, int detail, bool gold) const
            {
                const bool birch = !gold && rng.Next() < .39f;
                const auto trunk = Color(birch ? 0xf2e5c4 : 0x76452c);
                const auto shade = gold ? Mix(Color(0xe57227), Color(0xffc338), rng.Next())
                                        : Mix(Color(0x3e844f), Color(0xa6c343), rng.Next());
                const auto lean = Radial(rng.Next(0, Tau)) * (h * .092f);
                const auto fork = p + Up * (.44f * h) + lean * .35f;
                const auto crown = p + Up * (.89f * h) + lean;
                Stem(p - Up * .28f, fork, radius, radius * .69f, trunk, 5 + detail * 2);
                Stem(fork, crown, radius * .69f, radius * .22f, trunk, 5 + detail);
                if (detail)
                {
                    for (int i = 0; i < 5; ++i)
                    {
                        const auto root = Radial(i * Tau / 5.f) * (radius * rng.Next(2, 4));
                        Stem(p + Up * (radius * 1.6f), Base(p.x + root.x, p.z + root.z) - Up * .06f,
                             radius * .52f, .04f, trunk, 4);
                    }
                    if (birch)
                    {
                        // Attach tapered dark lenticels to individual facets of the trunk.
                        // Share the stem's basis so they remain flush on leaning birches.
                        const auto base = p - Up * .28f;
                        const auto axis = Unit(fork - base);
                        const auto u = Unit(Cross(axis, Vec3{0, 0, 1}));
                        const auto v = Cross(u, axis);
                        const int sides = 5 + detail * 2;
                        const auto edge = [&](int i, float t) {
                            const float angle = Tau * i / sides;
                            const auto d = u * std::cos(angle) + v * std::sin(angle);
                            return Mix(base, fork, t) + d * ((1.f - .31f * t) * radius + .002f);
                        };
                        Random scars{Hash(rng.seed)};
                        for (int i = 0; i < sides * 11; ++i)
                        {
                            const int face = i % sides;
                            const float t = scars.Next(.055f, .97f);
                            const float size = scars.Next(.003f, .019f);
                            const auto a = Mix(edge(face, t), edge(face + 1, t), scars.Next(.05f, .47f));
                            const auto b = edge(face + 1, t + size * .39f);
                            const auto c = Mix(edge(face, t + size), edge(face + 1, t + size), scars.Next(.09f, .66f));
                            Tri(a, c, b, Color(0x493935), Bark);
                        }
                    }
                }
                const float span = h * (birch ? .15f : .25f);
                const int limbs = 3 + detail * 2;
                const float offset = rng.Next(0, Tau);
                for (int i = 0; i <= limbs; ++i)
                {
                    const float t = float(i) / limbs;
                    const auto d = Radial(offset + i * 2.39996f);
                    const auto end = Mix(fork, crown, .37f + .63f * t) + d * ((1.f - t * .88f) * span);
                    const auto start = Mix(fork, crown, t * .58f);
                    if (detail)
                    {
                        const auto elbow = Mix(start, end, .59f) - Up * (h * .045f);
                        Stem(start, elbow, radius * .43f, radius * .29f, trunk, 4);
                        Stem(elbow, end, radius * .29f, .03f, trunk, 4);
                    }
                    const float width = span * rng.Next(.7f, 1.04f);
                    const auto color = shade * (.77f + t * .27f);
                    Clump(rng, end, {width, .68f * width, width}, color, Leaf, 4 + detail);
                    if (detail == 2)
                    {
                        for (int j = 0; j < 3; ++j)
                        {
                            const auto twig = end + Radial(rng.Next(0, Tau)) * width + Up * rng.Next(-.55f, .21f);
                            Clump(rng, twig, {.46f * width, .35f * width, .48f * width}, color, Leaf, 4);
                        }
                    }
                }
            }

            void Woods() const
            {
                Random random{381};
                for (int j = -9; j < 9; ++j)
                    for (int i = -9; i < 9; ++i)
                    {
                        const float x = 3.45f * i + random.Next(.35f, 3.1f);
                        const float z = 3.45f * j + random.Next(.35f, 3.1f);
                        const float distance = Distance(x, z);
                        if (distance < 2.4f || (distance < 5.f && z < 12.f && z > -5.f)) continue;
                        const int detail = distance < 8 && z < 15 && z > -20 ? 2 : distance < 18 ? 1 : 0;
                        const auto p = Base(x, z);
                        const float h = random.Next(6.f, 14.f);
                        const float r = h * random.Next(.017f, .036f);
                        Random shape{Hash(random.seed++)};
                        if (random.Next() < .72f) Spruce(shape, p, h, r, detail);
                        else Broadleaf(shape, p, h, r, detail, random.Next() < .13f);
                    }
                // Place landmark trees outside the trail corridor. The central maple
                // frames a gap in the spruce canopy as the player rounds the bend.
                Broadleaf(random, Base(Trail(-3.f) + 3.3f, -3.f), 8.f, .55f, 2, true);
                Broadleaf(random, Base(Trail(5) - 3.5f, 5), 10.f, .38f, 2, false);
                Spruce(random, Base(Trail(7) + 3.3f, 7), 12.f, .49f, 2);
                Spruce(random, Base(Trail(1) - 3.8f, 1), 9.f, .43f, 2);
                Spruce(random, Base(Trail(11) - 3.6f, 11), 10.f, .48f, 2);
                const auto a = Base(Trail(6) + 1.86f, 6) + Up * .23f;
                const auto b = Base(Trail(2) + 3.83f, 2) + Up * .16f;
                Stem(b, a, .31f, .34f, Color(0x71442b), 12, true);
                Stem(Mix(a, b, .34f), Mix(a, b, .34f) + Vec3{.37f, .65f, .1f},
                    .095f, .061f, Color(0x673c29), 6, true);
                for (int i = 0; i < 14; ++i)
                    Clump(random, Mix(a, b, random.Next(.06f, .98f)) + Up * .28f,
                          {.22f, .1f, .29f}, Color(0x82a43a), Grass, 5);

                // Broken stone circle around the end of the route, open to the path.
                for (int i = 0; i < 9; ++i)
                {
                    const auto d = Radial(i * Tau / 9.f);
                    const auto foot = Base(Trail(-18.f) + d.x * 3.2f, -18.f + d.z * 3.2f);
                    if (Distance(foot.x, foot.z) < 1.7f) continue;
                    const auto h = random.Next(1.3f, 3.4f);
                    const auto tip = foot + Up * h + d * random.Next(-.31f, .19f);
                    Stem(foot - Up * .32f, tip, .63f, .4f, Color(0x988875), 6, false, Stone);
                    Clump(random, tip, {.46f, .23f, .46f}, Color(0x799147), Stone, 6);
                    Clump(random, foot, {.87f, .61f, .82f}, Color(0x8c8173), Stone, 6);
                }

                // A distant belt beyond the playable area closes the view down the trail.
                for (int i = 0; i < 146; ++i)
                {
                    const auto d = Radial(Tau * i / 146.f);
                    const auto p = d * (random.Next(32.7f, 39.f) / std::max(std::abs(d.x), std::abs(d.z)));
                    Spruce(random, p, random.Next(10.f, 19.f), .42f, 0);
                }
            }

            void Fern(Random& rng, Vec3 base) const
            {
                const float start = rng.Next(0, Tau), size = rng.Next(.36f, .78f);
                for (int k = 0; k < 6; ++k)
                {
                    const auto d = Radial(start + k * Tau / 6);
                    const auto side = Cross(d, Up);
                    const float length = size * rng.Next(.62f, 1.24f);
                    const auto tint = Mix(Color(0x369650), Color(0xc3dc4a), rng.Next());
                    const auto point = [&](float t) {
                        return base + (d * t + Up * (t * (1.78f - 1.31f * t))) * length;
                    };
                    const auto mid = point(.45f);
                    Tri(base, mid + side * .025f, mid - side * .025f, tint, Grass);
                    Tri(mid - side * .025f, mid + side * .025f, point(1), tint, Grass);
                    for (int i = 1; i < 5; ++i)
                    {
                        const float t = i * .15f + .125f;
                        const auto here = point(t), next = point(t + .16f);
                        const auto wing = side * (length * (.23f - .17f * t));
                        Tri(here, next, next + wing + d * .033f, tint, Grass);
                        Tri(here, next - wing + d * .033f, next, tint, Grass);
                    }
                }
            }

            void Foxglove(Random& rng, Vec3 p) const
            {
                const float h = rng.Next(.39f, .87f);
                const auto axis = Up * h + Radial(rng.Next(0, Tau)) * .12f;
                const auto tint = Mix(Color(0x8e51d9), Color(0xf796d0), rng.Next());
                Stem(p, p + axis, .012f, .005f, Color(0x77a039), 3, false, Grass);
                for (int i = 0; i < 7; ++i)
                {
                    const auto d = Radial(i * 2.4f);
                    const auto side = Cross(d, Up);
                    const auto root = p + axis * (.48f + i * .082f);
                    const auto tip = root + d * (.094f - i * .008f) + Up * (i * .012f - .048f);
                    const auto rim = side * (.043f - i * .003f);
                    Tri(root, tip + rim, tip + Up * .04f, tint, Flower);
                    Tri(root, tip + Up * .04f, tip - rim, tint, Flower);
                    Tri(root, tip - rim, tip + rim, tint * .74f, Flower);
                }
            }

            void Floor() const
            {
                Random random{21212};
                for (int i = 0; i < 13500; ++i)
                {
                    const float z = random.Next(-24.f, 15.f);
                    const float side = random.Next() < .5f ? -1.f : 1.f;
                    const float t = random.Next();
                    const float gap = t * t * 11.f;
                    const float x = Trail(z) + side * (HalfWidth(z) + gap + random.Next(-.24f, .33f));
                    const auto base = Base(x, z) - Up * .024f;
                    const float patch = .5f + .22f * std::sin(x * 2.2f - z) + .21f * std::cos(z * 1.87f + x * 1.2f);
                    const float h = random.Next(.11f, .37f) * (.55f + patch) * std::min(.51f + gap, 1.f);
                    const auto tint = Mix(Color(0x407446), Color(0xbdca47), patch) * random.Next(.77f, 1.04f);
                    for (int j = 0; j < 4; ++j)
                    {
                        const auto d = Radial(random.Next(0, Tau));
                        const auto foot = base + d * .045f;
                        const auto wing = Cross(d, Up) * random.Next(.016f, .039f);
                        const auto tip = foot + (Up * random.Next(.6f, 1.25f) + d * random.Next(.12f, .76f)) * h;
                        Tri(foot - wing, tip, foot + wing, tint, Grass);
                    }
                }

                for (int i = 0; i < 650; ++i)
                {
                    const float z = random.Next(-25, 16);
                    const float x = Trail(z) + random.Next(-1.22f, 1.22f);
                    const float r = random.Next(.019f, .104f);
                    const auto tint = Mix(Color(0x845431), Color(0xf2c57f), random.Next());
                    Clump(random, Base(x, z), {r, .34f * r, .8f * r}, tint, Stone, 4);
                }
                for (int i = 0; i < 175; ++i)
                {
                    const float z = random.Next(-26, 19);
                    const float x = Trail(z) + (random.Next() < .5f ? -1.f : 1.f) * random.Next(1.7f, 11.f);
                    const float r = std::min(.5f * (Distance(x, z) - 1), random.Next(.24f, 1.65f));
                    const auto tint = Mix(Color(0x66544c), Color(0x8b9b9e), random.Next());
                    Clump(random, Base(x, z) - Up * .08f, {r, r * .8f, r * .73f}, tint, Stone, 7);
                }
                for (int i = 0; i < 205; ++i)
                {
                    const float z = random.Next(-23, 14);
                    const float x = Trail(z) + (random.Next() < .5f ? -1.f : 1.f) * random.Next(1.45f, 5.2f);
                    Fern(random, Base(x, z));
                }
                for (int i = 0; i < 47; ++i)
                {
                    const float z = random.Next(-22, 12);
                    const float x = Trail(z) + (random.Next() < .5f ? -1.f : 1.f) * random.Next(1.49f, 3.5f);
                    for (int k = 0; k < 6; ++k)
                        Foxglove(random, Base(x + random.Next(-.38f, .38f), z + random.Next(-.56f, .56f)));
                }
                for (int i = 0; i < 24; ++i)
                {
                    const float z = i ? random.Next(-22, 12) : 7.3f;
                    const float x = Trail(z) + (i && random.Next() < .5f ? 1.f : -1.f) * random.Next(1.24f, 1.83f);
                    for (int k = 0; k < 4; ++k)
                    {
                        const auto p = Base(x + random.Next(-.24f, .24f), z + random.Next(-.3f, .3f));
                        const float size = random.Next(.067f, .175f);
                        const auto top = p + Up * (size * 1.5f);
                        Stem(p, top, size * .29f, size * .18f, Color(0xffe6c6), 5, false, Flower);
                        Clump(random, top, {size, size * .83f, size}, Color(0xe84024), Flower, 6);
                    }
                }
            }
        };
    }

    Grove::Grove() { ResetVoxels(); }

    auto Grove::Index(int x, int y, int z) -> int
    {
        if (x < 0 || x >= Width || z < 0 || z >= Width || y < 0 || y >= Height) return -1;
        return (y * Width + z) * Width + x;
    }

    auto Grove::Block(int x, int y, int z) const -> unsigned char
    {
        const auto i = Index(x, y, z);
        return i < 0 ? 0 : m_blocks[i];
    }

    namespace
    {
        enum BlockType : unsigned char { Air, Earth, Turf, Track, Wood, Spruce, Maple, Brick };
        constexpr unsigned Palette[]{0, 0x9a5e3b, 0x92be4d, 0xdca969, 0x835030, 0x357653, 0xf6a32d, 0xc36a3a};

        auto Cell(float position) -> int { return int(std::floor(position / BlockSize)); }
        auto Elevation(float x, float z) -> int { return SeaLevel + Cell(HeightAt(x, z) + .5f * BlockSize); }
    }

    void Grove::ResetVoxels()
    {
        m_cursor = m_count = 0;
        for (auto& block : m_blocks) block = Air;
        for (int z = 0; z < Width; ++z)
            for (int x = 0; x < Width; ++x)
            {
                const float wx = (x - Width / 2 + .5f) * BlockSize;
                const float wz = (z - Width / 2 + .5f) * BlockSize;
                const int h = std::clamp(Elevation(wx, wz), 1, Height);
                const auto top = Distance(wx, wz) < HalfWidth(wz) ? Track : Turf;
                for (int y = 0; y < h; ++y)
                    m_blocks[Index(x, y, z)] = y + 1 == h ? top : Earth;
            }
        Random random{125};
        for (int z = 3; z < Width - 3; z += 5)
            for (int x = 3; x < Width - 3; x += 5)
            {
                const int cx = x + int(random.Next(-1.f, 2.f)), cz = z + int(random.Next(-1.f, 2.f));
                const float wx = (cx - Width / 2 + .5f) * BlockSize;
                const float wz = (cz - Width / 2 + .5f) * BlockSize;
                if (Distance(wx, wz) < 2.45f || random.Next() < .19f) continue;
                const int base = Elevation(wx, wz), h = int(random.Next(6.f, 17.f));
                const auto leaves = random.Next() < .21f ? Maple : Spruce;
                for (int y = 0; y <= h; ++y)
                {
                    const int radius = y < h / 2 ? 0 : y == h ? 1 : (y % 3 == 0 || leaves == Maple) ? 2 : 1;
                    for (int dz = -radius; dz <= radius; ++dz)
                        for (int dx = -radius; dx <= radius; ++dx)
                        {
                            if (dx * dx + dz * dz > radius * radius + 1) continue;
                            const auto i = Index(cx + dx, base + y, cz + dz);
                            if (i >= 0 && !m_blocks[i]) m_blocks[i] = !dx && !dz && y != h ? Wood : leaves;
                        }
                }
            }
    }

    auto Grove::Ground(float x, float z, bool voxel) const -> float
    {
        if (!voxel) return SurfaceAt(x, z);
        const int cx = Cell(x) + Width / 2, cz = Cell(z) + Width / 2;
        for (int y = Height - 1; y >= 0; --y)
        {
            const auto block = Block(cx, y, cz);
            if (block == Turf || block == Track || block == Earth || block == Brick)
                return float(y + 1 - SeaLevel) * BlockSize;
        }
        return -SeaLevel * BlockSize;
    }

    void Grove::BuildGrove(bool voxel, TriangleSink sink, void* context) const
    {
        Model model{sink, context};
        if (!voxel)
        {
            model.Terrain();
            model.Woods();
            model.Floor();
            return;
        }
        // Emit only faces next to air. The two tangents form an outward-facing basis.
        constexpr Vec3 directions[]{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
        for (int y = 0; y < Height; ++y)
            for (int z = 0; z < Width; ++z)
                for (int x = 0; x < Width; ++x)
                {
                    const auto block = Block(x, y, z);
                    if (!block) continue;
                    const auto center = Vec3{x - Width / 2 + .5f, y - SeaLevel + .5f, z - Width / 2 + .5f} * BlockSize;
                    const auto tint = Color(Palette[block]) * (.86f + float(Hash(Index(x, y, z)) % 16) * .01f);
                    for (int axis = 0; axis < 3; ++axis)
                        for (int sign : {-1, 1})
                        {
                            const auto normal = directions[axis] * float(sign);
                            if (Block(x + int(normal.x), y + int(normal.y), z + int(normal.z))) continue;
                            const auto face = center + normal * (.5f * BlockSize);
                            const auto u = directions[(axis + 1) % 3] * (.5f * BlockSize);
                            const auto v = directions[(axis + 2) % 3] * (.5f * BlockSize * sign);
                            model.Quad(face - u - v, face + u - v, face + u + v, face - u + v, tint, Voxel);
                        }
                }
    }

    auto Grove::EditVoxel(Vec3 eye, Vec3 direction, bool place) -> bool
    {
        direction = Unit(direction);
        const float origin[]{eye.x / BlockSize + Width / 2, eye.y / BlockSize + SeaLevel, eye.z / BlockSize + Width / 2};
        const float ray[]{direction.x, direction.y, direction.z};
        int cell[3], step[3];
        float crossing[3], stride[3];
        for (int i = 0; i < 3; ++i)
        {
            if (!std::isfinite(origin[i]) || !std::isfinite(ray[i]) || std::abs(origin[i]) > Width * 2) return false;
            cell[i] = int(std::floor(origin[i]));
            step[i] = ray[i] > 0 ? 1 : -1;
            stride[i] = ray[i] ? std::abs(1.f / ray[i]) : std::numeric_limits<float>::infinity();
            crossing[i] = ray[i] ? (cell[i] + (step[i] > 0) - origin[i]) / ray[i] : stride[i];
        }
        // Incremental grid traversal never steps over a thin corner of a block.
        int last = -1;
        const int start = Index(cell[0], cell[1], cell[2]);
        if (start >= 0 && m_blocks[start]) return false;
        while (true)
        {
            int axis = crossing[1] < crossing[0] ? 1 : 0;
            if (crossing[2] < crossing[axis]) axis = 2;
            if (crossing[axis] > 9.f / BlockSize) return false;
            cell[axis] += step[axis];
            crossing[axis] += stride[axis];
            const int index = Index(cell[0], cell[1], cell[2]);
            if (index >= 0 && m_blocks[index])
            {
                if (place && last < 0) return false;
                if (!place && cell[1] == 0) return false;
                const int target = place ? last : index;
                if (m_cursor == History)
                {
                    for (int i = 1; i < History; ++i) m_edits[i - 1] = m_edits[i];
                    --m_cursor;
                }
                const auto type = place ? Brick : Air;
                m_edits[m_cursor++] = {target, m_blocks[target], type};
                m_count = m_cursor;
                m_blocks[target] = type;
                return true;
            }
            last = index;
        }
    }

    auto Grove::Undo() -> bool
    {
        if (!m_cursor) return false;
        const auto& change = m_edits[--m_cursor];
        m_blocks[change.index] = change.before;
        return true;
    }

    auto Grove::Redo() -> bool
    {
        if (m_cursor == m_count) return false;
        const auto& change = m_edits[m_cursor++];
        m_blocks[change.index] = change.after;
        return true;
    }
}

#include "Grove.hpp"
#include <NGIN/Renderer/Woodland/Butterfly.hpp>

#include <algorithm>
#include <limits>

namespace Forest
{
    auto Trail(float z) -> float
    {
        return 1.65f * std::sin(.27f * z) + 1.7f * std::sin(.14f * z + .55f);
    }

    auto River(float x) -> float
    {
        return -7.f + .62f * std::sin((x + 2.2f) * .34f) + .08f * std::sin((x + 2.2f) * 1.4f);
    }

    namespace
    {
        constexpr Vec3 Up{0, 1, 0};
        constexpr float Tau = 6.28318530718f;
        constexpr float BlockSize = 2.f / 3.f;
        constexpr int SeaLevel = 12;
        enum Material : unsigned { Soil, Bark, Leaf, Grass, Stone, Flower, Path, Voxel, Heartwood, StreamWater = 12,
                                   FernSurface = 13, Pine = 16, Blade = 17 };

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

        auto InitialHeight(float x, float z) -> float
        {
            const float edge = std::clamp((Distance(x, z) - .8f) * .18f, 0.f, 1.f);
            const float hill = .62f * std::sin(.41f * x - .23f * z) + .57f * std::cos(.55f * z + .2f * x);
            const float range = std::max(std::abs(x), std::abs(z));
            const float wilderness = std::clamp((range - 26.f) / 29.f, 0.f, 1.f);
            const float ridge = .23f * std::clamp(range - 17.f, 0.f, 18.f);
            const auto soil = .34f * std::cos(.28f * z) - .028f * z + .05f * std::sin(x * 1.2f + z * .68f)
                + edge * (.9f + hill + .16f * std::sin(1.7f * x + .59f * z) + .14f * std::cos(z * 1.8f)) + ridge;
            const auto bed = std::clamp((2.85f - std::abs(z - River(x))) * .77f, 0.f, 1.f);
            const auto channel = bed * bed * (3 - 2 * bed) * std::clamp((16.f - std::abs(x)) * .4f, 0.f, 1.f);
            const float valley = soil + (-1.12f + hill * .24f - soil) * channel;
            if (!wilderness) return valley;
            const float hills = 4.7f * std::cos(.037f * x - .022f * z) + 3.1f * std::sin(.031f * z) +
                                1.65f * std::sin(.092f * x + .087f * z) + .58f * hill;
            const float high = std::clamp(.24f * (hills - 1.f), 0.f, 1.f);
            const float crags = high * (.71f * std::sin(.33f*x + .17f*z) + .43f * std::cos(.49f*z-.25f*x));
            const float upland = valley + (hills + crags + 4.f - valley) * wilderness * wilderness * (3 - 2 * wilderness);
            const float d = std::abs(z - ChannelZ(x, z));
            if (d >= 17.f) return upland;
            const float width = 2.35f + .68f * std::cos(.145f*x) + .48f * std::sin(.35f*x + .61f*z);
            const float water = Waterline(x);
            const float bank = water + std::clamp(.39f * (d - width), -.71f, 1.2f) + .087f * hill;
            const float t = std::clamp((d - 4.5f) / 12.5f, 0.f, 1.f);
            return std::lerp(bank, upland, t*t*(3 - 2*t));
        }

        // Barycentric sample of the same 50 cm triangles that the renderer receives.
        auto SurfaceAt(float x, float z, const NGIN::Scene::Landscape& landscape) -> float
        {
            const auto height = [&](float u, float v) { return InitialHeight(u, v) + landscape.Sample(u, v).raise; };
            const float u = std::floor(x * 2) * .5f, v = std::floor(z * 2) * .5f;
            const float s = (x - u) * 2, t = (z - v) * 2;
            const float b = height(u + .5f, v), c = height(u, v + .5f);
            if (s + t <= 1.f)
                return (1.f - s - t) * height(u, v) + s * b + t * c;
            return (s + t - 1.f) * height(u + .5f, v + .5f) + (1.f - t) * b + (1.f - s) * c;
        }

        struct Model
        {
            TriangleSink emit;
            void* context;
            const NGIN::Scene::Landscape& landscape;
            bool masked{};
            unsigned root{};

            auto DetailAt(Vec3 p) const -> Model { return {emit, context, landscape, masked, DetailRoot(p)}; }

            auto HeightAt(float x, float z) const -> float
            {
                return InitialHeight(x, z) + landscape.Sample(x, z).raise;
            }

            auto Base(float x, float z) const -> Vec3 { return {x, SurfaceAt(x, z, landscape), z}; }

            // Mask a whole plant without consuming a different sequence of
            // random numbers. Nearby untouched instances retain their shape.
            auto Scatter(Vec3 root, unsigned seed) const -> Model
            {
                const auto brush = landscape.Sample(root.x, root.z);
                return {emit, context, landscape, brush.exclude || Random{seed}.Next() >= brush.cover};
            }

            void Tri(Vec3 a, Vec3 b, Vec3 c, Vec3 tint, Material surface, Vec3 growth = {1, 1, 1}) const
            {
                if (!masked) emit(context, a, b, c, tint, unsigned(surface) | root, growth);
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
                    const float root = surface == Grass || surface == Flower ? 0.f : 1.f;
                    Tri(base + last * r0, top + last * r1, top + next * r1, color * value, surface, {root, 1, 1});
                    Tri(base + last * r0, top + next * r1, base + next * r0, color * value, surface, {root, 1, root});
                    if (cut)
                    {
                        // The open log shows growth rings inside a dark bark rim.
                        constexpr float rings[]{1.f, .85f, .68f, .61f, .37f, .32f};
                        constexpr unsigned colors[]{0x714029, 0xffc777, 0xc98a55, 0xefaf6a, 0xc17a44};
                        for (int j = 0; j < 5; ++j)
                            Quad(top + next * (rings[j] * r1), top + last * (rings[j] * r1),
                                 top + last * (rings[j+1] * r1), top + next * (rings[j+1] * r1),
                                 Color(colors[j]), Heartwood);
                        Tri(top, top + next * (rings[5] * r1), top + last * (rings[5] * r1), Color(0xda9453), Heartwood);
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
                    Tri(center - Up * size.y, rim[i], rim[j], mat == Flower ? Color(0xe5c88c) : shade * .8f, mat);
                    Quad(rim[i], crown[i], crown[j], rim[j], shade, mat);
                    const bool moss = mat == Stone && size.y > .22f && rng.Next() > .36f;
                    Tri(tip, crown[j], crown[i], moss ? Color(0x91aa43) : tint, mat);
                    if (mat == Flower)
                    {
                        // Cream scales on the fly agaric caps. Use points on
                        // each face so the spots follow its irregular pitch.
                        const auto a = Mix(crown[i], tip, i % 2 ? .18f : .52f);
                        const auto b = Mix(crown[j], tip, i % 2 ? .18f : .52f);
                        const auto p = Mix(a, b, .5f) + Up * (size.y * .017f);
                        const auto u = (b - a) * .19f;
                        const auto v = (tip - p) * .19f;
                        Quad(p - u, p + v, p + u, p - v, Color(0xffefd7), Flower);
                    }
                }
            }

            void Spruce(Random& rng, Vec3 p, float h, float radius, int detail) const
            {
                Random shoots{Hash(rng.seed)};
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
                    const auto peak = k + 1 == levels ? top : root + Up * (gap * 1.51f);
                    const auto shade = foliage * (.74f + t * .48f);
                    const int n = 5 + detail;
                    const float angle = rng.Next(0, Tau);
                    for (int i = 0; i < n; ++i)
                    {
                        const auto d = Radial(angle + i * Tau / n);
                        const auto side = Cross(d, Up) * (r * (detail ? .24f : .52f));
                        const auto outer = root + d * (r * rng.Next(.74f, 1.19f)) - Up * (r * rng.Next(.05f, .55f));
                        const auto mid = Mix(root, outer, .62f);
                        const auto left = mid - side + Up * (r * .12f), right = mid + side;
                        const auto value = shade * rng.Next(.84f, 1.08f);
                        Tri(peak, right, outer, value, Leaf, {.28f, .74f, 1});
                        Tri(peak, outer, left, value, Leaf, {.25f, 1, .77f});
                        if (!detail) continue;
                        Tri(base, left, outer, value * .8f, Leaf, {0, .72f, 1});
                        Tri(base, outer, right, value * .76f, Leaf, {0, 1, .69f});
                        // Swept, drooping sprays with gaps between the boughs.
                        // Keep this stream independent from the tree layout.
                        for (int j = 0; j < detail * 2 + 2; ++j)
                        {
                            const auto spread = side * (j % 2 ? 1.f : -1.f);
                            const auto origin = Mix(base, outer, .24f + float(j / 2) * .23f);
                            const auto tip = origin + d * (r * shoots.Next(.23f, .49f)) +
                                             spread * shoots.Next(.83f, 1.68f) - Up * (r * shoots.Next(.16f, .46f));
                            const auto stem = origin + spread * .87f + Up * (.09f * r);
                            Tri(origin, stem, tip, value * shoots.Next(.92f, 1.29f), Leaf, {.09f, .61f, 1});
                            Tri(origin, tip, Mix(origin, outer, .62f), value * .87f, Leaf, {.12f, 1, .79f});
                        }
                    }
                }
            }

            // Folded leaves fan out from the edge of a crown. Their lower
            // faces catch the warm backlight visible from the path.
            void Sprays(Random& rng, Vec3 center, float radius, Vec3 tint, int count) const
            {
                const float spin = rng.Next(0, Tau);
                for (int i = 0; i < count; ++i)
                {
                    const auto d = Radial(spin + i * 2.39996f);
                    const auto span = Cross(d, Up);
                    const float drop = rng.Next(-.51f, .87f);
                    const auto base = center + (d * (.63f - .4f * drop * drop) - Up * (.49f * drop)) * radius;
                    const auto tip = base + (d * rng.Next(.27f, .62f) - Up * rng.Next(.02f, .41f)) * radius;
                    const auto mid = Mix(base, tip, .61f) + Up * (.07f * radius);
                    const auto width = span * (radius * rng.Next(.08f, .24f));
                    const auto color = tint * rng.Next(.82f, 1.29f);
                    Tri(base, mid + width, tip, color, Leaf);
                    Tri(base, tip, mid - width, color * .86f, Leaf);
                }
            }

            void Broadleaf(Random& rng, Vec3 p, float h, float radius, int detail, bool gold) const
            {
                Random tips{Hash(rng.seed)};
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
                    const auto color = shade * (.84f + t * .27f);
                    Clump(rng, end, {width, .62f * width, width}, color, Leaf, 4 + detail);
                    if (detail) Sprays(tips, end, width, color, 12 * detail);
                    if (detail == 2)
                    {
                        for (int j = 0; j < 3; ++j)
                        {
                            const auto twig = end + Radial(rng.Next(0, Tau)) * width + Up * rng.Next(-.55f, .21f);
                            Clump(rng, twig, {.46f * width, .35f * width, .48f * width}, color, Leaf, 4);
                            Sprays(tips, twig, .56f * width, color, gold ? 32 : 14);
                        }
                    }
                }
            }

            // The skeleton, foliage masses and branch directions never depend on
            // resident detail. Each added spray contracts into one attachment.
            void WildTree(Random& rng, Vec3 p, float h, float radius, bool spruce, bool gold, bool fine,
                          bool horizon = false, bool forceBirch = false, bool forceMaple = false) const
            {
                Random tips{Hash(rng.seed ^ 0x4ab4c711)};
                const bool birch = forceBirch || (!forceMaple && !spruce && !gold && rng.Next() < .39f);
                const auto trunk = Color(birch ? 0xf2e5c4 : spruce ? 0x694234 : 0x67432e) * rng.Next(.79f, 1.15f);
                const auto leaf = spruce ? Mix(Color(0x134944), Color(0x739341), rng.Next()) :
                    gold ? Mix(Color(0xb63b1b), Color(0xffbb33), rng.Next()) :
                    Mix(Color(0x2d7647), Color(0xacc535), rng.Next());
                const auto lean = Radial(rng.Next(0, Tau)) * (h * (spruce ? .043f : .103f));
                const auto fork = p + Up * (h * .43f) + lean * .31f;
                const auto crown = p + Up * h + lean;
                const auto spread = h * rng.Next(spruce ? .108f : .14f, spruce ? .21f : .24f);
                const auto phase = rng.Next(0, Tau);
                // Use a separate stream for the lower crown boundary. Both
                // representations must agree on where the first whorl starts.
                const float skirt = Random{Hash(rng.seed ^ 711)}.Next(.16f,.47f);
                if (horizon)
                {
                    // Same dimensions, lean and pigments as the resident tree.
                    // Conical whorls or two overlapping lobes, at most 30 triangles.
                    Stem(p - Up * .32f, Mix(fork,crown,.56f), radius, radius*.36f, trunk, 3);
                    if (spruce)
                    {
                        for (int level = 0; level < 4; ++level)
                        {
                            const float t = level * .225f;
                            const auto base = Mix(p,crown,skirt+(1-skirt)*t);
                            const auto peak = Mix(p,crown,std::min(1.f,skirt+(1-skirt)*(t+.48f)));
                            Vec3 rim[6];
                            for (int k = 0; k < 6; ++k)
                                rim[k] = base + Radial(phase + level*.7f + Tau*k/6) * (spread * (1-.76f*t) * rng.Next(.73f,1.26f))
                                              - Up * (spread * rng.Next(.03f,.52f));
                            for (int k = 0; k < 6; ++k)
                                Tri(rim[k],peak,rim[(k+1)%6],leaf*(.58f+.41f*t),Pine,{.55f,1,.55f});
                        }
                    }
                    else
                    {
                        for (int level = 0; level < 2; ++level)
                        {
                            const auto center = Mix(fork,crown,.37f+.45f*level) + Radial(phase+level*3.1f)*(.29f*spread);
                            Vec3 rim[6];
                            for (int k = 0; k < 6; ++k)
                                rim[k] = center + Radial(phase + level*.83f + k*Tau/6) * (spread*rng.Next(.91f,1.62f))
                                         + Up * (spread*rng.Next(-.61f,.48f));
                            for (int k = 0; k < 6; ++k)
                            {
                                Tri(rim[k],center+Up*h*.207f,rim[(k+1)%6],leaf*.87f,Leaf,{.74f,1,.74f});
                                Tri(rim[(k+1)%6],center-Up*h*.15f,rim[k],leaf*.64f,Leaf,{.74f,.51f,.74f});
                            }
                        }
                    }
                    return;
                }
                Stem(p - Up * .31f, fork, radius, radius * .67f, trunk, 8);
                Stem(fork, crown, radius * .67f, .025f, trunk, 7);
                for (int i = 0; i < 5; ++i)
                {
                    const auto toe = Radial(phase + i * Tau / 5.f) * (radius * rng.Next(2.2f, 4.f));
                    Stem(p + Up * (radius * 1.9f), Base(p.x + toe.x, p.z + toe.z) - Up * .07f,
                         radius * .53f, .05f, trunk, 3);
                }
                // Dead lower limbs persist in the intermediate model. Each
                // fork follows the lean and narrows to a broken tip.
                for (int i = 0; i < 4; ++i)
                {
                    const auto t = tips.Next(.14f, spruce ? skirt : .41f);
                    const auto base = Mix(p, fork, t/.43f);
                    const auto d = Radial(phase + 2.4f*i);
                    const auto bend = base + (d + Up * tips.Next(-.36f,.57f)) * (radius * tips.Next(1.7f,3.8f));
                    const auto end = bend + (d + Up * tips.Next(-.42f,1.33f)) * (radius * 1.58f);
                    Stem(base, bend, radius*.31f, radius*.16f, trunk, 4);
                    Stem(bend, end, radius*.16f, .011f, trunk*.83f, 3);
                    const auto twig = end + Cross(d,Up) * radius + Up * (radius*tips.Next(.3f,1.7f));
                    if (fine) DetailAt(bend).Stem(bend, twig, radius*.095f, .005f, trunk*.77f, 3);
                }
                if (spruce)
                {
                    for (int i = 0; i < 36; ++i)
                    {
                        const float t = float(i) / 36;
                        const float r = spread * (1 - .86f * t) * rng.Next(.7f, 1.21f);
                        const auto d = Radial(phase + i * 2.39996f + rng.Next(-.29f, .29f));
                        const auto side = Cross(d, Up);
                        const auto base = Mix(p, crown, skirt + (1 - skirt) * t);
                        const auto tip = base + d * r - Up * r * rng.Next(.09f, .54f);
                        const auto mid = Mix(base, tip, .64f) - Up * (.11f * r);
                        const auto peak = i >= 31 ? crown : base + Up * (.44f * r + .042f * h);
                        const auto edge = side * (r * .33f);
                        const auto color = leaf * ((.7f + .49f * t) * rng.Next(.8f, 1.18f));
                        Tri(peak, mid + edge, tip, color, Pine, {.4f, .72f, 1});
                        Tri(peak, tip, mid - edge, color * .95f, Pine, {.4f, 1, .72f});
                        Tri(base, tip, mid + edge, color * .85f, Pine, {.19f, 1, .82f});
                        Tri(base, mid - edge, tip, color * .74f, Pine, {.19f, .82f, 1});
                        if (!fine) continue;
                        const auto bough = DetailAt(base);
                        bough.Stem(base, mid, .033f, .014f, trunk, 3);
                        for (int k = 0; k < 6; ++k)
                        {
                            const auto a = Mix(base, tip, .17f + (k / 2) * .23f);
                            const auto b = a + edge * ((k % 2 ? -1 : 1) * tips.Next(.84f, 1.61f)) +
                                           (d * .36f - Up * tips.Next(.12f, .44f)) * r;
                            const auto sprig = DetailAt(a);
                            sprig.Tri(a, b, Mix(a, tip, .59f), color * tips.Next(.95f, 1.28f), Pine, {.25f, 1, .81f});
                            sprig.Tri(a, b + Up * (.16f * r), b, color * .8f, Pine, {.25f, .9f, 1});
                            if (k % 2 == 0)
                                sprig.Tri(b, b + (d*.13f - Up*.29f) * r, Mix(a,b,.61f) - Up*(r*.07f),
                                          color*.87f, Pine, {1,1,.71f});
                        }
                    }
                    return;
                }
                for (int i = 0; i < 6; ++i)
                {
                    const float t = float(i) / 5;
                    const auto d = Radial(phase + i * 2.39996f);
                    const auto start = Mix(fork, crown, t * .6f);
                    const auto end = Mix(fork, crown, .19f + .81f * t) + d * (spread * (1.f - t * .79f));
                    const auto elbow = Mix(start, end, .59f) - Up * (h * .046f);
                    Stem(start, elbow, radius * .43f, radius * .29f, trunk, 4);
                    Stem(elbow, end, radius * .29f, .03f, trunk, 4);
                    const float r = spread * rng.Next(.54f, .95f);
                    const auto color = leaf * (.8f + t * .29f);
                    Clump(rng, end, {r, .65f * r, r}, color, Leaf, 5);
                    if (!fine) continue;
                    for (int j = 0; j < 5; ++j)
                    {
                        const auto tip = end + Radial(phase + j * 2.4f) * (.78f * r) + Up * (r * tips.Next(-.56f,.31f));
                        const auto twig = DetailAt(tip);
                        twig.Stem(end, tip, .027f, .007f, trunk, 3);
                        twig.Clump(tips, tip, {.38f*r, .31f*r, .35f*r}, color, Leaf, 4);
                        twig.Sprays(tips, tip, .68f*r, color, 7);
                    }
                }
            }

            // Understory dogwood. Two planes meet at each midrib. Opposing
            // leaf pairs alternate around a crooked stem towards the light.
            void Thicket(Random& rng, Vec3 root, float scale, bool autumn, bool blossom) const
            {
                const auto tint = autumn ? Mix(Color(0x9b331e),Color(0xe88724),rng.Next()) :
                                            Mix(Color(0x28633f),Color(0xb7bf31),rng.Next());
                const auto wood = Color(0x70442a);
                const auto phase = rng.Next(0,Tau);
                for (int stem = 0; stem < 4; ++stem)
                {
                    const auto dir = Radial(phase + 2.4f * stem);
                    const auto node = root + (Up * .39f + dir * .23f) * scale;
                    const auto tip = node + (Up * rng.Next(.19f,.81f) + dir * .23f) * scale;
                    Stem(root, node, .023f*scale, .012f*scale, wood, 3);
                    Stem(node, tip, .012f*scale, .003f, wood, 3);
                    for (int i = 0; i < 8; ++i)
                    {
                        const auto origin = Mix(node,tip,.11f + (i/2)*.29f);
                        const auto out = Radial(phase + stem + (i/2)*1.57f + (i%2)*3.14f);
                        const auto axis = out + Up * rng.Next(-.39f, .81f);
                        const auto r = rng.Next(.128f,.247f) * std::sqrt(scale);
                        const auto ridge = origin + (axis * .5f + Up * .14f) * r;
                        const auto point = origin + axis * r;
                        const auto width = Cross(out,Up)*(.33f*r);
                        const auto pigment = tint * rng.Next(.69f,1.21f);
                        for (float side : {1.f,-1.f})
                        {
                            const auto edge = ridge + width*side - Up*(r*.12f);
                            Tri(origin,edge,ridge,pigment*.84f,FernSurface,{0,.5f,.5f});
                            Tri(ridge,edge,point,pigment,FernSurface,{.5f,.5f,1});
                        }
                    }
                    if (!blossom) continue;
                    for (int k = 0; k < 8; ++k)
                    {
                        const auto v = Radial(k*2.4f);
                        const auto r = rng.Next(.046f,.098f);
                        const auto mid = tip + (v + Up)*r;
                        const auto edge = Cross(v,Up)*.027f;
                        const auto color = Color(autumn ? 0xb81612 : 0xfff4c9) * rng.Next(.87f,1.19f);
                        Tri(tip,mid - edge,mid + edge,color,Flower,{0,.22f,.22f});
                        Tri(mid - edge,mid + edge,mid + Up*.042f,color,Flower,{.22f,.22f,.26f});
                    }
                }
            }

            // Lower limbs spread into the light below the main canopy.
            void Bough(Random& rng, Vec3 base, Vec3 reach, Vec3 bark, Vec3 tint) const
            {
                const auto side = Unit(Cross(reach, Up));
                const auto bend = base + reach * .41f + Up * .41f;
                const auto end = base + reach;
                Stem(base, bend, .16f, .1f, bark, 7);
                Stem(bend, end, .105f, .026f, bark, 6);
                for (int i = 0; i < 13; ++i)
                {
                    const float t = float(i) / 13;
                    const auto root = Mix(bend, end, t);
                    const auto elbow = root + side * ((i % 2 ? -1.f : 1.f) * (.8f - t * .6f)) + Up * rng.Next(-.39f, .44f);
                    const auto tip = elbow + reach * .15f - Up * rng.Next(.03f, .41f);
                    Stem(root, elbow, .047f, .029f, bark, 4);
                    Stem(elbow, tip, .029f, .012f, bark, 3);
                    for (int j = 0; j < 4; ++j)
                    {
                        const auto p = Mix(elbow, tip, j * .33f);
                        const float r = rng.Next(.18f, .48f);
                        const auto color = Mix(tint, Color(0xffcc48), rng.Next(0, .51f));
                        Sprays(rng, p, r, color, 21);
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
                        const bool conifer = random.Next() < .72f;
                        const bool golden = !conifer && random.Next() < .13f;
                        if (p.y < -.32f && std::abs(z - River(x)) < 2.f) continue;
                        const auto paint = landscape.Sample(x, z);
                        if (paint.exclude) continue;
                        using NGIN::Scene::Biome;
                        const auto species = Random{Hash(shape.seed)}.Next() < paint.biomeWeight ? paint.biome : Biome::Natural;
                        if (species == Biome::Meadow) continue;
                        if (species != Biome::Natural)
                            WildTree(shape, p, h, r, species == Biome::Spruce, species == Biome::Autumn, false,
                                     false, species == Biome::Birch, species == Biome::Autumn);
                        else if (conifer) Spruce(shape, p, h, r, detail);
                        else Broadleaf(shape, p, h, r, detail, golden);
                    }
                // Place landmark trees outside the trail corridor. The central maple
                // frames a gap in the spruce canopy as the player rounds the bend.
                Broadleaf(random, Base(Trail(-3.f) + 3.3f, -3.f), 8.f, .55f, 2, true);
                Broadleaf(random, Base(Trail(5) - 3.5f, 5), 10.f, .38f, 2, false);
                Spruce(random, Base(Trail(7) + 3.3f, 7), 12.f, .49f, 2);
                Spruce(random, Base(Trail(1) - 3.8f, 1), 9.f, .43f, 2);
                Spruce(random, Base(Trail(11) - 3.6f, 11), 10.f, .48f, 2);
                Random branches{1435};
                Bough(branches, Base(Trail(5) - 3.5f, 5) + Up * 2.34f, {-1.9f, -.3f, .54f},
                      Color(0xcbbba1), Color(0x82be39));
                const auto maple = Base(Trail(-3.f) + 3.3f, -3.f) + Up * 2.76f;
                Bough(branches, maple, {3.43f, -.61f, 1.18f}, Color(0x84472b), Color(0xef6c19));
                Bough(branches, maple, {-2.61f, .18f, .83f}, Color(0x84472b), Color(0xef6c19));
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
                    Tri(base, mid + side * .025f, mid - side * .025f, tint, Grass, {0, .45f, .45f});
                    Tri(mid - side * .025f, mid + side * .025f, point(1), tint, Grass, {.45f, .45f, 1});
                    for (int i = 1; i < 5; ++i)
                    {
                        const float t = i * .15f + .125f;
                        const auto here = point(t), next = point(t + .16f);
                        const auto wing = side * (length * (.23f - .17f * t));
                        const Vec3 growth{t, t + .16f, t + .16f};
                        Tri(here, next, next + wing + d * .033f, tint, Grass, growth);
                        Tri(here, next - wing + d * .033f, next, tint, Grass, growth);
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
                    const float t = .48f + i * .082f;
                    const auto root = p + axis * t;
                    const auto tip = root + d * (.094f - i * .008f) + Up * (i * .012f - .048f);
                    const float r = .039f - i * .003f;
                    // A hood, a projecting lip and a pale, spotted throat.
                    // Weight the attachment by its height on the flexible stem.
                    const auto left = tip - side * r, right = tip + side * r;
                    const auto lip = tip - Up * (.88f * r) + d * (.39f * r);
                    const auto top = tip + Up * r;
                    const auto a = Mix(root, top, .68f) - side * (.73f * r);
                    const auto b = Mix(root, top, .68f) + side * (.73f * r);
                    const Vec3 weight{t, t, t};
                    Tri(root, right, b, tint, Flower, weight);
                    Tri(root, b, a, tint * 1.15f, Flower, weight);
                    Tri(root, a, left, tint * .92f, Flower, weight);
                    Tri(top, b, right, tint * 1.12f, Flower, weight);
                    Tri(top, a, b, tint * 1.21f, Flower, weight);
                    Tri(top, left, a, tint, Flower, weight);
                    Tri(root, left, lip, tint * .77f, Flower, weight);
                    Tri(root, lip, right, tint * .85f, Flower, weight);
                    Tri(Mix(lip, tip, .47f), Mix(left, tip, .47f), Mix(right, tip, .58f),
                        Color(0xffdfaa), Flower, weight);
                }
            }

            void Wayside() const
            {
                Random rng{2019};
                for (int i = 0; i < 53; ++i)
                {
                    const float z = rng.Next(-21, 12);
                    const float x = Trail(z) + (i % 2 ? -1.f : 1.f) * rng.Next(1.03f, 1.77f);
                    for (int j = 0; j < 5; ++j)
                    {
                        const auto p = Base(x + rng.Next(-.23f, .23f), z + rng.Next(-.34f, .34f));
                        const auto top = p + Radial(rng.Next(0, Tau)) * .12f + Up * rng.Next(.19f, .47f);
                        const auto plant = Scatter(p, rng.seed);
                        plant.Stem(p, top, .007f, .004f, Color(0x75a340), 3, false, Grass);
                        const float size = rng.Next(.039f, .079f);
                        const auto slope = Radial(rng.Next(0, Tau)) * .7f;
                        for (int k = 0; k < 8; ++k)
                        {
                            const auto d = Radial(k * Tau / 8);
                            const auto side = Cross(d, Up) * (.24f * size);
                            const auto tip = top + (d + Up * (.23f + d.x * slope.x + d.z * slope.z)) * size;
                            const auto edge = Mix(top, tip, .74f);
                            plant.Quad(top, edge - side, tip, edge + side, Color(0xfff8d7), Flower);
                            plant.Tri(top + Up * (size * .32f), Mix(top, edge - side, .39f),
                                Mix(top, edge + side, .39f), Color(0xffb620), Flower);
                        }
                    }
                }

                // Small drifts of folded leaves collect at the trail edges.
                for (int i = 0; i < 880; ++i)
                {
                    const float z = rng.Next(-23.f, 13.f);
                    const float x = Trail(z) + (i % 2 ? 1.f : -1.f) * (HalfWidth(z) - rng.Next(-.24f, 1.17f));
                    const auto d = Radial(rng.Next(0, Tau)) * rng.Next(.036f, .094f);
                    const auto span = Cross(d, Up) * .51f;
                    const auto p = Base(x, z) + Up * .008f;
                    const auto a = p - d * .72f, b = p + d + Up * rng.Next(.001f, .033f);
                    const auto tint = Mix(Color(0xc45822), Color(0xffc33e), rng.Next());
                    Tri(a, p - span + Up * .014f, b, tint, Flower, {});
                    Tri(a, b, p + span, tint * .74f, Flower, {});
                }
            }

            void Floor() const
            {
                Wayside();
                Random random{21212};
                for (int i = 0; i < 13500; ++i)
                {
                    const float z = random.Next(-24.f, 15.f);
                    const float side = random.Next() < .5f ? -1.f : 1.f;
                    const float t = random.Next();
                    const float gap = t * t * 11.f;
                    const float x = Trail(z) + side * (HalfWidth(z) + gap + random.Next(-.24f, .33f));
                    const auto base = Base(x, z) - Up * .024f;
                    const auto plant = Scatter(base, Hash(unsigned(i) + 71));
                    const auto cover = landscape.Sample(x, z).cover;
                    const float patch = .5f + .22f * std::sin(x * 2.2f - z) + .21f * std::cos(z * 1.87f + x * 1.2f);
                    const float h = random.Next(.11f, .37f) * (.55f + patch) * std::min(.51f + gap, 1.f);
                    const auto tint = Mix(Color(0x407446), Color(0xbdca47), patch) * random.Next(.77f, 1.04f);
                    for (int j = 0; j < 4; ++j)
                    {
                        const auto d = Radial(random.Next(0, Tau));
                        const auto foot = base + d * .045f;
                        const auto wing = Cross(d, Up) * random.Next(.016f, .039f);
                        const auto tip = foot + (Up * random.Next(.6f, 1.25f) + d * random.Next(.12f, .76f)) * h;
                        plant.Tri(foot - wing, tip, foot + wing, tint, Grass, {0, 1, 0});
                    }
                    if (cover > 1 && Random{Hash(unsigned(i))}.Next() < cover - 1)
                        plant.Tri(base - Vec3{.03f,0,0}, base + Vec3{.05f,h,.07f}, base + Vec3{.03f,0,0},
                                  tint, Grass, {0,1,0});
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
                    const auto p = Base(x, z);
                    Scatter(p, random.seed).Fern(random, p);
                }
                for (int i = 0; i < 47; ++i)
                {
                    const float z = random.Next(-22, 12);
                    const float x = Trail(z) + (random.Next() < .5f ? -1.f : 1.f) * random.Next(1.49f, 3.5f);
                    for (int k = 0; k < 6; ++k)
                    {
                        const auto p = Base(x + random.Next(-.38f, .38f), z + random.Next(-.56f, .56f));
                        Scatter(p, random.seed).Foxglove(random, p);
                    }
                }
                for (int i = 0; i < 24; ++i)
                {
                    const float z = i ? random.Next(-22, 12) : 7.3f;
                    const float x = Trail(z) + (i && random.Next() < .5f ? 1.f : -1.f) * random.Next(1.24f, 1.83f);
                    for (int k = 0; k < 4; ++k)
                    {
                        const auto p = Base(x + random.Next(-.24f, .24f), z + random.Next(-.3f, .3f));
                        const auto mushroom = Scatter(p, random.seed);
                        const float size = random.Next(.067f, .175f);
                        const auto top = p + Up * (size * 1.5f);
                        mushroom.Stem(p, top, size * .29f, size * .18f, Color(0xffe6c6), 5, false, Flower);
                        mushroom.Clump(random, top, {size, size * .83f, size}, Color(0xe84024), Flower, 6);
                    }
                }
            }
        };
    }

    // The channel is independent of page boundaries. A shallow gravel
    // bed meets a continuous ribbon at a common water level on both banks.
    auto ChannelZ(float x, float z) -> float
    {
        const auto reach = std::floor(z / 246.f);
        return (reach + .5f) * 246.f + 19.f * std::sin(x * .037f + reach) +
               4.7f * std::cos(x * .121f - reach * 3.f) + 1.16f * std::sin(x * .25f);
    }

    auto Waterline(float x) -> float { return 2.3f + .72f * std::sin(x * .019f); }

    auto Height(float x, float z, const NGIN::Scene::Landscape& landscape) noexcept -> float
    {
        return SurfaceAt(x, z, landscape);
    }

    void PlantedTree(const NGIN::Scene::TreePlacement& tree, const NGIN::Scene::Landscape& landscape,
                     TriangleSink sink, void* context, bool horizon)
    {
        using NGIN::Scene::Tree;
        const Model model{sink, context, landscape};
        Random random{Hash(unsigned(tree.id) ^ Hash(unsigned(tree.id >> 32)))};
        const bool fir = tree.species == Tree::Spruce, maple = tree.species == Tree::Maple;
        const float h = (fir ? 10.f : maple ? 6.8f : 8.f) * tree.scale;
        model.WildTree(random, model.Base(tree.x, tree.z), h, h * (maple ? .034f : .021f),
                       fir, maple, false, horizon, tree.species == Tree::Birch, maple);
    }

    auto Grow(Cell cell, bool detailed, TriangleSink sink, void* context,
              const NGIN::Scene::Landscape& landscape, bool includeFringe, bool horizon) -> Population
    {
        if (!cell.Wild() && !(cell.Within() && includeFringe && detailed)) return {};
        const auto seed = Hash(unsigned(cell.x) * 0x9e3779b9u + unsigned(cell.z) * 0x65d200cfu);
        const float x0 = float(cell.x * Cell::Side), z0 = float(cell.z * Cell::Side);
        // Cull strokes to this tile, with a halo for roots crossing a seam.
        NGIN::Scene::Landscape local;
        for (const auto& stroke : landscape.strokes)
            if (std::abs(stroke.x - x0 - 8) <= stroke.radius + 12 &&
                std::abs(stroke.z - z0 - 8) <= stroke.radius + 12)
                local.strokes.PushBack(stroke);
        const Model model{sink, context, local};

        // Keep exactly the collision tessellation at both detail levels. A halo
        // is unnecessary because the height field uses global lattice points.
        constexpr int edges = Cell::Side * 2;
        float heights[edges + 1][edges + 1];
        const int stride = horizon ? 4 : 1;
        for (int j = 0; j <= edges; j += stride)
            for (int i = 0; i <= edges; i += stride)
                heights[j][i] = model.HeightAt(x0 + .5f * i, z0 + .5f * j);
        const auto position = [&](int i, int j) { return Vec3{x0 + .5f * i, heights[j][i], z0 + .5f * j}; };
        const auto sample = [&](float x, float z) {
            if (horizon) return model.Base(x,z);
            const auto u = (x - x0) * 2, v = (z - z0) * 2;
            const int i = std::min(int(u), edges - 1), j = std::min(int(v), edges - 1);
            const float s = u - i, t = v - j;
            const float b = heights[j][i + 1], c = heights[j + 1][i];
            const float h = s + t <= 1 ? (1 - s - t) * heights[j][i] + s * b + t * c
                                        : (s + t - 1) * heights[j + 1][i + 1] + (1 - t) * b + (1 - s) * c;
            return Vec3{x, h, z};
        };
        // Broad changes in canopy and soil stretch across many cell boundaries.
        const auto biome = [&](Vec3 p) {
            const auto brush = local.Sample(p.x,p.z);
            const float native = .48f + .27f * std::sin(.068f*p.z - .042f*p.x) + .25f * std::sin(.103f*p.x + .03f*p.z);
            using NGIN::Scene::Biome;
            const float painted = brush.biome == Biome::Autumn ? .84f : brush.biome == Biome::Meadow ? .37f : .18f;
            return std::lerp(native, painted, brush.biomeWeight);
        };
        const auto moisture = [](Vec3 p) {
            const float floodplain = std::clamp(1.3f - .17f * std::abs(p.z - ChannelZ(p.x,p.z)), 0.f, 1.f);
            return std::clamp(.65f - .042f * p.y + .22f * std::sin(.19f * p.x + .26f * p.z) + floodplain, 0.f, 1.f);
        };
        const auto immersed = [](Vec3 p) {
            return std::abs(p.z - ChannelZ(p.x, p.z)) < 4.5f && p.y < Waterline(p.x);
        };
        const auto fringe = [](Vec3 p) {
            return std::abs(p.z) > 26 || Distance(p.x, p.z) > 11.6f || p.z > 15;
        };
        const bool central = !cell.Wild();
        if (!central)
        {
            for (int j = 0; j < edges; j += stride)
                for (int i = 0; i < edges; i += stride)
                {
                    const auto a = position(i, j), b = position(i + stride, j), c = position(i, j + stride);
                    const float slope = (std::abs(b.y - a.y) + std::abs(c.y - a.y)) / stride;
                    const auto herb = Mix(Color(0x9f833c), Color(0x517442), moisture(a));
                    const float litter = std::clamp(1.52f*biome(a) - .56f + .27f*std::sin(.47f*a.x + .62f*a.z), 0.f, 1.f);
                    const auto soil = Mix(herb, Color(0x845132), litter);
                    const auto gravel = std::clamp(1.42f - .32f*std::abs(a.z - ChannelZ(a.x,a.z)), 0.f, 1.f);
                    const auto color = Mix(soil, Color(0x968368), std::max(gravel, std::clamp(3.f*slope - .57f,0.f,1.f)));
                    model.Tri(a, c, b, color, Soil);
                    model.Tri(b, c, position(i + stride, j + stride), color, Soil);
                }
            for (int i = 0; i < edges; ++i)
            {
                const auto edge = [&](int n, float side) {
                    const float x = x0 + .5f * n;
                    const auto z = std::clamp(ChannelZ(x, z0 + 8) + side, z0, z0 + 16.f);
                    return Vec3{x, Waterline(x), z};
                };
                const auto a = edge(i, -4.5f), b = edge(i, 4.5f);
                const auto c = edge(i+1, 4.5f), d = edge(i+1, -4.5f);
                if (a.z != b.z) model.Tri(a,b,d,Color(0x3f918e),StreamWater);
                if (c.z != d.z) model.Tri(b,c,d,Color(0x3f918e),StreamWater);
            }
        }

        // Leave three varying gaps per sixteen plots. Identity is (cell,
        // plot), so refining a distant stand cannot move its neighbours.
        Population population;
        Vec3 trunks[13];
        for (unsigned index = 0; !central && index < 13; ++index)
        {
            const auto plot = (seed + index * 7) % 16;
            Random layout{Hash(seed ^ (plot * 0x915c35b9u))};
            const auto x = x0 + 4 * (plot % 4) + layout.Next(.85f, 3.15f);
            const auto z = z0 + 4 * (plot / 4) + layout.Next(.85f, 3.15f);
            auto p = sample(x, z);
            if (immersed(p))
            {
                Random shore{Hash(layout.seed ^ 0x739abef1)};
                // Keep the original plot identity, but move flooded roots to
                // the driest available gap along this reach of the stream.
                float best = -1;
                for (int j = 0; j < 20; ++j)
                {
                    const auto sx = shore.Next(.57f, 15.43f), sz = shore.Next(.57f, 15.43f);
                    auto q = sample(x0 + sx, z0 + sz);
                    if (immersed(q)) continue;
                    float gap = 16;
                    for (int k = 0; k < int(population.trees); ++k)
                    {
                        const auto d = q - trunks[k];
                        gap = std::min(gap, d.x*d.x + d.z*d.z);
                    }
                    if (gap > best) { best = gap; p = q; }
                }
                if (best < 0) continue;
            }
            const auto paint = local.Sample(p.x, p.z);
            using NGIN::Scene::Biome;
            const auto chosen = Random{Hash(layout.seed ^ 1031)}.Next() < paint.biomeWeight ? paint.biome : Biome::Natural;
            if (paint.exclude || (chosen == Biome::Meadow && index > 1)) continue;
            trunks[population.trees++] = p;
            const auto damp = moisture(p);
            const auto fall = biome(p);
            const auto glade = std::clamp((fall - .64f) * 4.1f,0.f,1.f);
            const float h = (layout.Next(5.1f,12.5f) + damp*3.5f) * (1 - glade*.54f);
            const float radius = h * layout.Next(.014f, .033f);
            const bool spruce = layout.Next() < .98f - .47f*damp - .36f*fall;
            const bool golden = layout.Next() < .07f + std::clamp(2.f*fall - .9f,0.f,.85f);
            Random shape{Hash(layout.seed)};
            model.WildTree(shape, p, h, radius, chosen == Biome::Spruce || (chosen == Biome::Natural && spruce),
                           chosen == Biome::Autumn || (chosen == Biome::Natural && golden), detailed, horizon,
                           chosen == Biome::Birch, chosen == Biome::Autumn);
        }
        // Planting is independent of scatter and deliberately survives exclusion strokes.
        if (!central)
            for (const auto& tree : landscape.trees)
                if (tree.x >= x0 && tree.x < x0+16 && tree.z >= z0 && tree.z < z0+16)
                    PlantedTree(tree, local, sink, context, horizon);
        if (horizon) return population;
        // Rocky outcrops, rotting trunks and young trees break up sight lines
        // below the canopy. Keep these landmarks on the permanent page.
        const auto allowed = [&](Vec3 p) {
            return (!central || fringe(p)) && !immersed(p) && !local.Sample(p.x, p.z).exclude;
        };
        for (unsigned index = 0; index < 7; ++index)
        {
            Random rng{Hash(seed ^ (index * 0x7ab313d1u + 0x39e9))};
            const auto x = x0 + rng.Next(1,15), z = z0 + rng.Next(1,15);
            const auto base = sample(x,z);
            if (!allowed(base)) continue;
            const auto damp = moisture(base);
            const auto form = central ? model.DetailAt(base) : model;
            const auto drift = Radial(rng.Next(0,Tau));
            if (index < 4)
            {
                const auto size = rng.Next(.29f,1.31f) * (base.y > 7 ? 1.65f : 1.f);
                const auto stone = Mix(Color(0x483d38),Color(0x99928a),rng.Next());
                for (int k = 0; k < 4; ++k)
                {
                    const auto p = base + Radial(rng.Next(0,Tau)) * (size * .4f * k);
                    const auto r = size * (1 - k*.25f);
                    auto foot = model.Base(p.x,p.z);
                    if (allowed(foot))
                        form.Clump(rng, foot - Up * (.13f*r), {r,r*rng.Next(.55f,1.16f),r*.82f},stone,Stone,6);
                }
            }
            else if (index == 4 && rng.Next() < .72f)
            {
                const auto t = base + drift * rng.Next(1.4f,3.8f);
                const auto tip = model.Base(t.x,t.z) + Up * .17f;
                if (!allowed(tip) || (central && std::abs(tip.y - base.y) > 5)) continue;
                form.Stem(base + Up*.12f,tip,.23f,.16f,Color(0x593426),7,true);
                form.Stem(Mix(base,tip,.56f),Mix(base,tip,.56f) + Up*.53f + drift*.21f,.083f,.043f,Color(0x643a29),4);
                for (int k = 0; k < 4; ++k)
                    form.Clump(rng,Mix(base,tip,(k+.5f)*.18f) + Up*.22f,{.32f,.11f,.22f},Color(0x78972c),Stone,4);
            }
            else if (damp > .25f)
            {
                const float h = rng.Next(.8f,3.3f);
                form.Spruce(rng,base,h,h*.027f,0);
            }
        }
        if (!detailed) return population;

        // A few of the wayside daisies are within the authored clearing,
        // outside the normal scatter region. Keep these flights on the same
        // detail pages as wild ones, including their brush exclusions.
        if (central)
        {
            constexpr float stops[]{8.1f, 7.4f, 5.2f, 3.9f, 1.3f, -.7f, -3.4f, -10.6f, -12.7f, -15.1f, -18.3f, -19.1f};
            for (unsigned i = 0; i < std::size(stops); ++i)
            {
                const float z = stops[i], x = Trail(z) + (i % 2 ? -1.32f : 1.24f);
                if (x < x0 || z < z0 || x >= x0 + Cell::Side || z >= z0 + Cell::Side) continue;
                const auto brush = local.Sample(x, z);
                if (brush.exclude || Random{Hash(i)}.Next() >= brush.cover) continue;
                Butterfly::Build(sink, context, sample(x,z) + Up * (1.1f + .15f * (i % 3)), Hash(i + 319));
            }
        }

        // Group small flowers by habitat and hue. Use one pivot per plant so
        // petals, seed heads and stalks keep their attachments as they recede.
        for (unsigned patch = 0; patch < 24; ++patch)
        {
            Random rng{Hash(seed ^ (patch * 0x76bd5189u + 0x992d))};
            const auto x = x0 + rng.Next(1,15), z = z0 + rng.Next(1,15);
            const auto center = sample(x,z);
            if (!allowed(center)) continue;
            const float wet = moisture(center), autumn = biome(center);
            const auto hue = Color(autumn > .63f ? 0xfbad21 : wet > .57f ? 0xa581ff : 0xfff0c7);
            for (int k = 0; k < 6; ++k)
            {
                const auto pos = center + Radial(rng.Next(0,Tau)) * rng.Next(0,.92f);
                const auto base = sample(pos.x,pos.z);
                if (!allowed(base)) continue;
                const auto brush = local.Sample(pos.x,pos.z);
                if (rng.Next() >= brush.cover) continue;
                const auto plant = model.DetailAt(base);
                if (patch < 3)
                {
                    if (k >= 3) break;
                    const float r = rng.Next(.048f,.14f);
                    const auto top = base + Up * (r*1.52f);
                    plant.Stem(base,top,r*.24f,r*.18f,Color(0xf6ddb0),4,false,Flower);
                    plant.Clump(rng,top,{r,.67f*r,r},Color(0xde4125),Flower,5);
                }
                else if (patch < 6)
                {
                    if (k >= 3) break;
                    plant.Foxglove(rng,base);
                }
                else if (patch < 10)
                {
                    if (k >= 3) break;
                    plant.Fern(rng,base);
                }
                else
                {
                    const float size = rng.Next(.046f,.084f);
                    const auto top = base + Up * rng.Next(.25f,.66f) + Radial(rng.Next(0,Tau))*.079f;
                    if (!k && (patch == 11 || patch == 17 || patch == 22))
                        Butterfly::Build(sink, context, top + Up * .66f, Hash(rng.seed));
                    plant.Tri(base - Vec3{.008f,0,0},top,base + Vec3{.008f,0,.005f},Color(0x9bad36),Grass,{0,1,0});
                    for (int j = 0; j < 6; ++j)
                    {
                        const auto d = Radial(j * Tau / 6);
                        const auto side = Cross(d,Up) * (.31f*size);
                        const auto tip = top + (d + Up * (.39f + .33f*d.x))*size;
                        const auto mid = Mix(top,tip,.74f);
                        plant.Tri(top,mid + side,tip,hue,Flower);
                        plant.Tri(top,tip,mid - side,hue*.94f,Flower);
                        plant.Tri(top + Up*(size*.26f),Mix(top,mid + side,.44f),Mix(top,mid - side,.44f),
                                  Color(0xff9a0a),Flower);
                    }
                }
            }
        }

        // Root a few dense shrub colonies in each glade, leaving connected
        // open ground between them. The same patches straddle cell edges.
        for (unsigned index = 0; index < 19; ++index)
        {
            Random rng{Hash(seed ^ (index * 0x7ced7141u + 373))};
            const auto x = x0 + rng.Next(.05f,15.95f), z = z0 + rng.Next(.05f,15.95f);
            const auto p = sample(x,z);
            if (!allowed(p) || rng.Next() >= local.Sample(x,z).cover) continue;
            const float shelter = .45f + .27f*std::cos(.42f*x-.34f*z) + .28f*std::sin(.52f*z+.33f*x);
            if (shelter < rng.Next(.04f,.59f)) continue;
            const auto size = rng.Next(.58f,1.49f) * (.59f + moisture(p)*.49f + .36f*shelter);
            const bool blossom = rng.Next() < .34f;
            model.DetailAt(p).Thicket(rng,p,size,biome(p) > .67f,blossom);
        }

        // Stratified understorey. The clear radius of a trunk excludes grass.
        // Bare scree, gaps in the canopy and wet hollows change the species mix.
        for (unsigned patch = 0; patch < 40 * 36; ++patch)
        {
            Random rng{Hash(seed + patch * 0x4f1bbcddu)};
            const auto x = x0 + (patch % 40 + rng.Next(.07f, .93f)) * (Cell::Side / 40.f);
            const auto z = z0 + (patch / 40 + rng.Next(.07f, .93f)) * (Cell::Side / 36.f);
            auto base = sample(x, z);
            if (central && !fringe(base)) continue;
            if (immersed(base) && base.y < Waterline(x) - .09f) continue;
            float radius2 = 9;
            const auto brush = local.Sample(x, z);
            if (brush.exclude || Random{Hash(seed ^ patch)}.Next() >= brush.cover) continue;
            for (unsigned index = 0; index < population.trees; ++index)
            {
                const auto tree = trunks[index];
                const auto d = base - tree;
                radius2 = std::min(radius2, d.x * d.x + d.z * d.z);
            }
            if (radius2 < .21f) continue;
            const int i = int((x - x0) * 2), j = int((z - z0) * 2);
            const float slope = std::abs(heights[j][i + 1] - heights[j][i]) +
                                std::abs(heights[j + 1][i] - heights[j][i]);
            if (slope > .47f) continue;
            ++population.clumps;
            const auto damp = moisture(base);
            const auto sun = std::min(1.f, radius2 * .18f);
            base.y -= .024f;
            if (damp > .55f && sun < .6f && rng.Next() < .017f)
            {
                model.DetailAt(base).Fern(rng, base);
                continue;
            }
            const auto patchColor = std::clamp(.5f + .27f*std::cos(.95f*x + .45f*z) + .21f*std::sin(.27f*x - .95f*z),0.f,1.f);
            const auto spring = Mix(Color(0x438645), Color(0xc9d243), sun * .58f + patchColor * .42f);
            const auto fall = Mix(Color(0x975427), Color(0xedbc41), patchColor);
            const auto tint = Mix(spring,fall,std::clamp((biome(base) - .5f) * 3, 0.f, 1.f)) * rng.Next(.72f, 1.16f);
            const float size = rng.Next(.21f,.49f) * (.91f + damp*.53f) * (.64f+.89f*patchColor) * (1 - slope*.73f);
            const auto blades = brush.cover > 1 && Random{Hash(~seed + patch)}.Next() < brush.cover - 1 ? 5 : 4;
            for (int blade = 0; blade < blades; ++blade)
            {
                const auto dir = Radial(rng.Next(0, Tau));
                const auto foot = base + dir * (.049f + .024f*blade);
                const auto width = Cross(dir, Up) * rng.Next(.047f, .089f);
                const auto tip = foot + (Up * rng.Next(.55f, 1.22f) + dir * rng.Next(.27f, 1.16f)) * size;
                const auto plant = model.DetailAt(base);
                if (blade >= 2)
                {
                    // Fan the fine blades along the actual slope. A level
                    // card either floats or sinks on hummocks and stream banks.
                    const auto fan = width * (1.61f + .56f*patchColor);
                    const auto at = [&](Vec3 p) {
                        const float dx = (heights[j][i+1] - heights[j][i])*2;
                        const float dz = (heights[j+1][i] - heights[j][i])*2;
                        return p + Up * (dx*(p.x-x) + dz*(p.z-z));
                    };
                    plant.Tri(at(foot-fan), tip + Up*(size*.17f), at(foot+fan), tint, Blade, {0, 1, 0});
                    continue;
                }
                // A grass ribbon bends over a raised knee. Darken the foot
                // where the surrounding tuft screens out the sky.
                const auto knee = Mix(foot,tip,.59f) + (Up*.224f - dir*.087f)*size;
                const auto edge = width*.146f;
                const auto deep = tint * (.74f + .11f*sun);
                plant.Tri(foot-width*.227f, knee-edge, foot+width*.227f, deep, Grass, {0,.53f,0});
                plant.Tri(foot+width*.227f, knee-edge, knee+edge, tint*.92f, Grass, {0,.53f,.53f});
                plant.Tri(knee-edge,tip,knee+edge,tint, Grass, {.53f,1,.53f});
                if (blade == 0 && patch % 9 == 0 && sun > .49f)
                {
                    const auto head = base + (Up*1.72f + dir*.45f)*size;
                    const auto straw = Mix(tint,Color(0xf9da91),.69f);
                    plant.Tri(base, head, base+width*.18f, straw, Grass,{0,.91f,0});
                    for (int j = 0; j < 5; ++j)
                    {
                        const auto a = Mix(base,head,.77f + .053f*j);
                        const auto bract = width*(j%2 ? .39f : -.39f);
                        plant.Tri(a, a+bract + Up*.05f, a + bract*.39f + Up*.064f, straw, Flower, {.88f,.95f,1});
                    }
                }
            }
        }
        return population;
    }

    Grove::Grove(const NGIN::Scene::Landscape& landscape) : m_landscape(landscape) { ResetVoxels(); }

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

        auto VoxelCell(float position) -> int { return int(std::floor(position / BlockSize)); }
        auto Elevation(float x, float z) -> int { return SeaLevel + VoxelCell(InitialHeight(x, z) + .5f * BlockSize); }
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
        if (!voxel) return SurfaceAt(x, z, m_landscape);
        const int cx = VoxelCell(x) + Width / 2, cz = VoxelCell(z) + Width / 2;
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
        Model model{sink, context, m_landscape};
        if (!voxel)
        {
            model.Terrain();
            model.Woods();
            model.Floor();
            for (const auto& tree : m_landscape.trees)
                if (tree.x >= -32 && tree.x < 32 && tree.z >= -32 && tree.z < 32)
                    PlantedTree(tree, m_landscape, sink, context);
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

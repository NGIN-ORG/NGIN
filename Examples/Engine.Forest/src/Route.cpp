#include "Route.hpp"

#include <NGIN/IO/FileView.hpp>
#include <algorithm>
#include <stdexcept>
#include <string>

namespace Forest
{
    auto Deck(float z) -> float { return .39f + z * (.048f - .031f * z); }

    namespace
    {
        constexpr Vec3 X{1, 0, 0}, Y{0, 1, 0}, Z{0, 0, 1};
        constexpr float Pi = 3.14159265f;
        constexpr unsigned Bark = 1, Leaf = 2, Stone = 4;
        constexpr unsigned Iron = 0x392d29, Brass = 0xb88240, Gold = 0xffb747;

        // All landmark passes use the same opaque triangle stream, including
        // the depth-only shadow maps and visibility seed.
        auto Visible(const NGIN::Scene::Tint& tint) -> bool { return tint.channels[3] >= .5f; }

        auto Paint(unsigned rgb, float scale = 1) -> Vec3
        {
            return Vec3{float(rgb >> 16), float((rgb >> 8) & 255), float(rgb & 255)} * (scale / 255);
        }

        auto Circle(float t) -> Vec3 { return {std::cos(t), std::sin(t), 0}; }

        // All dimensions are local metres. The animated foliage weight travels
        // through the same triangle stream as the rest of the woodland.
        struct Craft
        {
            TriangleSink emit;
            void* context;

            void Face(Vec3 a, Vec3 b, Vec3 c, Vec3 d, Vec3 tint, unsigned material) const
            {
                emit(context, a, b, c, tint, material, {1, 1, 1});
                emit(context, a, c, d, tint, material, {1, 1, 1});
            }

            void Box(Vec3 center, Vec3 x, Vec3 y, Vec3 z, Vec3 tint, unsigned material) const
            {
                for (float sign : {-1.f, 1.f})
                {
                    const auto wall = [&](Vec3 u, Vec3 v, Vec3 n)
                    {
                        const auto o = center + n * sign;
                        u = u * sign;
                        Face(o - u - v, o + u - v, o + u + v, o - u + v, tint, material);
                    };
                    wall(x, y, z);
                    wall(z, x, y);
                    wall(y, z, x);
                }
            }

            void Rod(Vec3 a, Vec3 b, float r, float end, unsigned rgb, unsigned mat, int sides = 6) const
            {
                const auto axis = Unit(b - a);
                const auto u = Unit(Cross(axis, std::abs(axis.y) < .85f ? Y : Z));
                const auto v = Cross(u, axis);
                auto last = u;
                for (int i = 1; i <= sides; ++i)
                {
                    const auto t = i * (2 * Pi / sides);
                    const auto next = i == sides ? u : u * std::cos(t) + v * std::sin(t);
                    Face(a + last * r, b + last * end, b + next * end, a + next * r,
                         Paint(rgb, .93f + .07f * std::cos(float(i))), mat);
                    last = next;
                }
            }

            void Ring(Vec3 origin, float radius, float width, float depth, unsigned rgb, unsigned mat) const
            {
                for (int i = 0; i < 48; ++i)
                {
                    const auto a = Circle((i + .5f) * (2 * Pi / 48));
                    const Vec3 lateral{-a.y, a.x, 0};
                    Box(origin + a * radius, lateral * ((radius + width) * .066f), a * width, Z * depth, Paint(rgb), mat);
                }
            }

            // Trailing stems carry pairs of folded leaves. A separate phase per
            // strand keeps the growth patterns coherent across the lintel.
            void Ivy(Vec3 root, float drop, float phase) const
            {
                auto p = root;
                for (int i = 1; i <= 11; ++i)
                {
                    const auto t = i / 11.f;
                    const float bend = std::sin(phase + 8 * t);
                    const auto q = root + Vec3{t * .1f * bend, -drop * t, t * .1f * std::cos(5 * t + phase)};
                    Rod(p, q, .007f, .006f, 0x55632f, Bark, 3);
                    const auto side = (i % 2 ? X : X * -1.f) + Z * (.4f * bend);
                    const auto tip = p + (side * .117f - Y * .1f) * (1.21f - t * .67f);
                    const auto middle = (tip + p) * .5f;
                    const auto width = (side + Y) * (.053f - t * .024f);
                    const auto tint = Paint(i % 3 ? 0x79a838 : 0xb0c644, .84f + .24f * bend);
                    emit(context, p, middle + width, tip, tint, FernLeaf, {0, .45f, .88f});
                    emit(context, p, tip, middle - width + Z * .031f, tint * .78f, FernLeaf, {0, .88f, .55f});
                    p = q;
                }
            }

            void Arch() const
            {
                // Three stacked courses on each side, a pair of bronze
                // lantern brackets, and an irregular fan of voussoirs.
                constexpr float shoulder = 2.12f, radius = 1.24f;
                for (float sign : {-1.f, 1.f})
                {
                    const auto x = X * (1.51f * sign);
                    for (int k = 0; k < 6; ++k)
                    {
                        const auto scale = .98f + .08f * std::cos(k * 13.91f + sign);
                        const auto p = x + Y * (shoulder + (k - 5.5f) * .5f);
                        Box(p, X * (.27f * scale), Y * .246f, Z * (.36f * scale), Paint(0x918779, scale), Masonry);
                        if (!k || k == 5 || k == 2)
                            Box(p + Y * .20f, X * .344f, Y * .067f, Z * .414f, Paint(0x817766), Masonry);
                    }
                    const auto hook = x + Y * 2.51f;
                    Rod(hook, hook + Z * .66f - X * (.28f * sign), .046f, .035f, Iron, Bronze);
                    Rod(x + Y * 2.18f + Z * .29f, hook + Z * .56f - X * (.24f * sign), .028f, .024f, Brass, Bronze);
                    for (int i = 0; i < 4; ++i)
                        Ivy(x + Vec3{(i - 1.5f) * .175f, 2.14f, .456f},
                            .5f + .98f * std::abs(std::sin(i * 3.7f + sign)), i + sign);
                }

                const Vec3 center{0, shoulder, 0};
                for (int i = 0; i < 17; ++i)
                {
                    const auto a = Circle((i + .015f) * Pi / 17);
                    const auto b = Circle((i + .985f) * Pi / 17);
                    const auto keystone = i == 8;
                    const auto block = [&](float inner, float outer, float depth, unsigned tint, unsigned mat)
                    {
                        const auto p = center + a * inner, q = center + b * inner;
                        const auto r = center + b * outer, s = center + a * outer;
                        const auto d = Z * depth;
                        const auto color = Paint(tint, .93f + .08f * std::sin(41.f * i));
                        Face(p + d, s + d, r + d, q + d, color, mat);
                        Face(p - d, q - d, r - d, s - d, color, mat);
                        Face(p - d, p + d, q + d, q - d, color * .74f, mat);
                        Face(s - d, r - d, r + d, s + d, color, mat);
                        Face(p - d, s - d, s + d, p + d, color * .78f, mat);
                        Face(q - d, q + d, r + d, r - d, color * .78f, mat);
                    };
                    const auto outer = 1.72f + .05f * std::sin(i * 1.72f);
                    block(keystone ? 1.03f : radius, keystone ? 1.99f : outer, keystone ? .48f : .363f,
                          keystone ? 0xb8a384 : 0x8b8173, Masonry);
                    block(radius + .05f, radius + .096f, .387f, Brass, Bronze);
                    if (keystone) continue;
                    block(outer - .04f, outer + .09f, .39f, 0x738a37, Stone);
                    if (i % 3 != 1)
                        for (int j = 0; j < 3; ++j)
                            Ivy(center + Circle((i + j * .29f + .13f) * Pi / 17) * outer + Z * .403f,
                                .34f + .52f * std::abs(std::sin(7.5f * i + j)), i * 1.37f + j);
                }
                const auto seal = center + Vec3{0, 1.51f, .50f};
                Ring(seal, .24f, .026f, .041f, Brass, Bronze);
                const Vec3 u{.076f, .131f, 0}, v{.076f, -.131f, 0};
                Box(seal, u, v, Z * .043f, Paint(Gold), Luminous);
            }

            void Lamp() const
            {
                Rod(Y * .28f, Y * .64f, .018f, .015f, Iron, Bronze);
                Rod(Y * .18f, Y * .32f, .235f, .039f, 0x49453c, Bronze, 8);
                Rod(Y * .167f, Y * .185f, .24f, .24f, Brass, Bronze, 8);
                Rod(Y * -.205f, Y * .174f, .123f, .145f, 0xffc158, Luminous, 8);
                for (int i = 0; i < 8; ++i)
                {
                    const Vec3 d{std::cos(i * Pi / 4), 0, std::sin(i * Pi / 4)};
                    Rod(d * .13f - Y * .201f, d * .151f + Y * .18f, .011f, .014f, Iron, Bronze, 4);
                }
                Rod(Y * -.203f, Y * -.166f, .154f, .154f, Brass, Bronze, 8);
                Rod(Y * -.304f, Y * -.203f, .02f, .154f, Iron, Bronze, 8);
                Rod(Y * -.405f, Y * -.302f, .012f, .052f, Gold, Luminous, 6);
            }

            void Bell(Vec3 crown, float scale) const
            {
                // Cast bell profile with a flared lip, gold bands and an
                // amber clapper. The open lower rim is visible from below.
                const auto point = [&](float t) { return crown - Y * (scale * t); };
                const auto band = [&](float a, float b, float r, float end, unsigned color, unsigned material) {
                    Rod(point(a), point(b), scale * r, scale * end, color, material, 16);
                };
                band(0, .08f, .04f, .21f, Brass, Bronze);
                band(.08f, .14f, .21f, .28f, 0x97633b, Bronze);
                band(.14f, .23f, .28f, .31f, Brass, Bronze);
                band(.23f, .56f, .31f, .36f, 0x86614a, Bronze);
                band(.56f, .72f, .36f, .43f, Brass, Bronze);
                band(.72f, .79f, .43f, .51f, 0x96673b, Bronze);
                band(.79f, .84f, .52f, .52f, Brass, Bronze);
                band(.16f, .18f, .29f, .31f, Gold, Luminous);
                band(.73f, .76f, .46f, .49f, Gold, Luminous);
                band(.51f, .94f, .035f, .035f, Iron, Bronze);
                band(.88f, .98f, .018f, .112f, Gold, Luminous);
                band(.98f, 1.17f, .112f, .008f, Gold, Luminous);
                for (int i = 0; i < 16; ++i)
                {
                    const Vec3 d{std::cos(i * Pi / 8), 0, std::sin(i * Pi / 8)};
                    const auto anchor = point(.39f) + d * (.342f * scale);
                    const auto u = Cross(d, Y) * (.033f * scale);
                    Box(anchor, u + Y * (.078f * scale), u - Y * (.078f * scale), d * (.018f * scale),
                        Paint(i % 2 ? Gold : Brass), i % 2 ? Luminous : Bronze);
                }
            }

            void Bridge() const
            {
                for (int i = -15; i <= 15; ++i)
                {
                    const auto z = i * .23f;
                    const auto width = 1.16f + .054f * std::sin(i * 3.21f);
                    const auto color = Paint(0x9d6943, .92f + .14f * std::sin(i * 2.13f));
                    Box({0, Deck(z) - .064f, z}, X * width, Y * .064f, Z * .109f, color, Timber);
                    for (float side : {-1.f, 1.f})
                    {
                        const auto nail = Vec3{side * .87f, Deck(z), z};
                        Box(nail, X * .018f, Y * .004f, Z * .018f, Paint(Iron), Bronze);
                    }
                }
                for (float side : {-1.f, 1.f})
                {
                    Vec3 last{};
                    for (int i = -2; i <= 2; ++i)
                    {
                        const auto z = i * 1.62f;
                        const auto p = Vec3{side * 1.09f, Deck(z), z};
                        const auto h = side < 0 && i == -2 ? 2.13f : .84f;
                        if (h > 1)
                            Rod(p + Y * 2.02f, p + Y * 2.02f + Z * .78f, .064f, .053f, 0x73523a, Timber);
                        Box(p + Y * ((h - 1.57f) * .5f), X * .092f, Y * ((h + 1.57f) * .5f), Z * .092f,
                            Paint(0x744831), Timber);
                        Box(p + Y * h, X * .113f, Y * .055f, Z * .113f, Paint(Brass), Bronze);
                        if (i != -2)
                        {
                            const auto mid = (p + last) * .5f;
                            Box(mid - Y * .18f, X * .107f, Y * .114f, (p - last) * .51f, Paint(0x613f29), Timber);
                            Rod(last + Y * .69f, p + Y * .69f, .047f, .047f, 0xb9925b, Timber);
                            Rod(last + Y * .49f, mid + Y * .29f, .02f, .02f, 0xb9925b, Timber);
                            Rod(mid + Y * .29f, p + Y * .49f, .02f, .02f, 0xb9925b, Timber);
                        }
                        last = p;
                    }
                }
            }

            void Sanctuary() const
            {
                for (int i = 0; i < 4; ++i)
                    Box(Y * (.14f * i - .31f), X * (2.18f - .18f * i), Y * .11f, Z * (1.54f - .18f * i),
                        Paint(0x9f907c), Masonry);
                const auto center = Y * 2.4f;
                Ring(center, 1.94f, .20f, .23f, 0x837b6d, Masonry);
                Ring(center, 1.68f, .038f, .23f, Brass, Bronze);
                Ring(center + Z * .245f, 1.78f, .011f, .018f, Gold, Luminous);
                const auto suspension = center + Y * 1.72f;
                Rod(suspension, center + Y * .61f, .042f, .04f, Iron, Bronze);
                Ring(center + Y * .86f, .215f, .029f, .052f, Brass, Bronze);
                Bell(center + Y * .66f, 1.34f);
                for (int i = 0; i < 23; ++i)
                {
                    const auto d = Circle((i + .3f) * Pi / 23);
                    const auto origin = center + d * 2.11f + Z * .23f;
                    Ivy(origin, .42f + .63f * std::abs(std::cos(i * .83f)), i);
                    if (i % 3)
                        Ivy(origin + X * .095f, .84f + .49f * std::abs(std::sin(i * .47f)), i + .7f);
                }
                for (float side : {-1.f, 1.f})
                {
                    const auto post = X * (side * 1.21f);
                    Rod(post, post + Y * 1.31f, .41f, .26f, 0x898273, Masonry, 8);
                    Rod(post + Y * 1.25f, post + Y * 1.36f, .33f, .36f, Brass, Bronze, 8);
                    for (int k = 0; k < 2; ++k)
                    {
                        const auto d = Circle(.73f + .26f * k);
                        const auto p = center + Vec3{side * d.x, d.y, 0} * 1.69f;
                        const auto end = p - Y * (1.11f - .69f * k);
                        Rod(p, end, .012f, .011f, Brass, Bronze);
                        Bell(end, .31f - .062f * k);
                    }
                }
            }

            void Watercourse() const
            {
                for (int i = -64; i < 64; ++i)
                {
                    const auto p = [&](int u, int v)
                    {
                        const auto x = u * .25f;
                        const auto width = 2.12f * std::clamp((16.1f - std::abs(x)) * .42f, .1f, 1.f);
                        return Vec3{x, -.35f, River(x) + v * .125f * width};
                    };
                    for (int j = -8; j < 8; ++j)
                        Face(p(i, j), p(i, j + 1), p(i + 1, j + 1), p(i + 1, j), Paint(0x3f918e), Water);
                }
            }
        };
    }

    Route::Route(const char* path)
    {
        NGIN::IO::FileView file;
        if (!file.Open(NGIN::IO::Path(path))) throw std::runtime_error(std::string("Cannot open route ") + path);
        const auto bytes = file.Data();
        auto scene = NGIN::Scene::Parse({reinterpret_cast<const char*>(bytes.data()), bytes.size()});
        if (!scene) throw std::runtime_error(scene.error().CStr());
        m_sites = NGIN::World::World(*scene).Extract();
        m_landscape = std::move(scene->landscape);
        Place();
    }

    Route::Route(const NGIN::World::Snapshot& snapshot, const NGIN::Scene::Landscape& landscape)
        : m_sites(snapshot), m_landscape(landscape)
    {
        Place();
    }

    void Route::Place()
    {
        unsigned terrain = 0, lights = 0;
        for (const auto& site : m_sites.objects)
        {
            if (site.mesh.value < Woodland || site.mesh.value > Brook)
                throw std::runtime_error("Unknown Briar mesh on object " + std::to_string(site.id));
            const auto pose = NGIN::Math::RelativeToOrigin<float>(site.current, {});
            for (float value : pose.MatrixValue())
                if (!std::isfinite(value)) throw std::runtime_error("Route transform exceeds renderer range");
            if (site.mesh.value == Lantern && Visible(site.tint))
            {
                if (lights == m_lights.size()) throw std::runtime_error("Briar supports up to 32 visible lanterns");
                const auto p = pose.Translation();
                const auto& tint = site.tint.channels;
                m_lights[lights++] = {{p.X(), p.Y(), p.Z()}, {tint[0], tint[1], tint[2]}};
            }
            if (site.mesh.value == Brook && Visible(site.tint))
            {
                // Anchor the sound of running water to the same transformed centreline as the mesh.
                for (int i = -3; i <= 3; ++i)
                {
                    const float x = 5.f * i;
                    const auto p = NGIN::Math::TransformPoint(pose, NGIN::Math::Vector3F{x, -.35f, River(x)});
                    m_brook.PushBack({p.X(), p.Y(), p.Z()});
                }
            }
            if (site.mesh.value == Crossing)
            {
                const auto inverse = NGIN::Math::TryInverse(site.current);
                if (!inverse) throw std::runtime_error("Singular footbridge transform");
                m_walkways.PushBack({*inverse, site.current.Translation().Y()});
            }
            if (site.mesh.value == Woodland)
            {
                ++terrain;
                if (site.current != NGIN::Math::AffineMatrix3D{})
                    throw std::runtime_error("The woodland terrain reference must remain at the world origin");
            }
        }
        if (terrain != 1) throw std::runtime_error("Expected one woodland terrain reference");
    }

    void Route::BuildSite(Site site, const Grove& grove, TriangleSink sink, void* context)
    {
        const Craft detail{sink, context};
        switch (site)
        {
        case Woodland: grove.BuildGrove(false, sink, context); break;
        case Gate: detail.Arch(); break;
        case Lantern: detail.Lamp(); break;
        case Crossing: detail.Bridge(); break;
        case Shrine: detail.Sanctuary(); break;
        case Brook: detail.Watercourse(); break;
        }
    }

    void Route::Build(const Grove& grove, TriangleSink sink, void* context, bool includeWoodland,
                      NGIN::UInt64* source) const
    {
        struct Placement
        {
            NGIN::Math::AffineMatrix3F pose;
            Vec3 multiplier;
            TriangleSink sink;
            void* context;
        };
        for (const auto& site : m_sites.objects)
        {
            if (source) *source = site.id;
            if (site.mesh.value == Woodland)
            {
                if (includeWoodland) grove.BuildGrove(false, sink, context);
                continue;
            }
            if (!Visible(site.tint)) continue;
            // Canopy decodes each packed channel by squaring it. Apply the
            // square root here to preserve the scene's linear multiplier.
            const auto& tint = site.tint.channels;
            Placement place{NGIN::Math::RelativeToOrigin<float>(site.current, {}),
                            {std::sqrt(tint[0]), std::sqrt(tint[1]), std::sqrt(tint[2])}, sink, context};
            BuildSite(Site(site.mesh.value), grove,
                [](void* data, Vec3 a, Vec3 b, Vec3 c, Vec3 rgb, unsigned mat, Vec3 growth)
                {
                    const auto& placement = *static_cast<const Placement*>(data);
                    const auto point = [&](Vec3 p)
                    {
                        const auto v = NGIN::Math::TransformPoint(placement.pose, NGIN::Math::Vector3F{p.x, p.y, p.z});
                        return Vec3{v[0], v[1], v[2]};
                    };
                    const auto m = placement.multiplier;
                    const Vec3 color{rgb.x * m.x, rgb.y * m.y, rgb.z * m.z};
                    placement.sink(placement.context, point(a), point(b), point(c), color, mat, growth);
                }, &place);
        }
    }

    auto Route::Floor(float x, float z, float terrain) const -> float
    {
        for (const auto& deck : m_walkways)
        {
            // Intersect a world vertical with the local quadratic deck.
            auto height = deck.height;
            for (int i = 0; i < 4; ++i)
            {
                const auto p = NGIN::Math::TransformPoint(deck.inverse, NGIN::Math::Vector3D{x, height, z});
                const auto slope = deck.inverse(1, 1) - (.048 - .062 * p.Z()) * deck.inverse(2, 1);
                if (std::abs(slope) < 1e-6) break;
                const auto delta = (p.Y() - Deck(float(p.Z()))) / slope;
                if (std::abs(delta) < .001)
                {
                    if (std::abs(p.X()) < 1.16 && std::abs(p.Z()) < 3.56) terrain = std::max(terrain, float(height));
                    break;
                }
                height -= delta;
            }
        }
        return terrain;
    }

}

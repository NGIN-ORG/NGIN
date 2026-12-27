#include "Island.hpp"
#include <NGIN/Math/Geometry.hpp>
#include <cmath>

namespace Island
{
    namespace
    {
        auto Color(UInt32 rgb) -> R::Material
        {
            return {float(rgb >> 16) / 255, float((rgb >> 8) & 255) / 255, float(rgb & 255) / 255, 1};
        }
    }

    Scene::Scene(float time)
    {
        const auto block = [&](float x, float y, float z, float w, float h, float d, UInt32 rgb) {
            terrain.PushBack({terrain.Size() + 1, {7501},
                              Math::AffineMatrix3F{w,0,0,x, 0,h,0,y, 0,0,d,z}, Color(rgb)});
        };
        // Offset layers of exposed basalt, loam, moss and the brook.
        for (int j = -3; j <= 3; ++j)
            for (int i = -3; i <= 3; ++i)
            {
                if (i * i + j * j > 12) continue;
                const int n = (i + 4) * 31 + (j + 4) * 67;
                const float x = i * .72f, z = j * .72f;
                const float thickness = 1.65f - (i*i + j*j) * .082f + .12f * (n % 4);
                const bool river = i == -1;
                block(x, -.3f, z, .71f, thickness, .71f, n % 3 ? 0x564254 : 0x463750);
                block(x, -.17f, z, .72f, .13f, .72f, 0xac6045);
                const auto moss = n % 3 ? 0x91c660 : 0x78ae55;
                block(x, river ? -.04f : 0, z, .72f, river ? .13f : .17f, .72f, river ? 0x48bfd6 : moss);
                if (river)
                {
                    block(x + .13f, -.024f, z + .08f * std::sin(time * 2 + j), .31f, .02f, .04f, 0x8cfff9);
                    continue;
                }
                if ((i < 0 || j > 0) && n % 4)
                {
                    for (int k = 0; k < 4; ++k)
                    {
                        const float h = .07f + .027f * ((n + k) % 4);
                        block(x - .22f + k * .086f, h, z + .14f * (k % 2), .052f, h, .046f, 0x48a14e);
                    }
                    if (n % 2)
                        block(x - .13f, .185f, z + .04f, .105f, .09f, .098f, n % 5 ? 0xffae42 : 0xff7857);
                }
            }
        for (int i = 0; i < 6; ++i)
        {
            const float x = -1.02f + .12f * i;
            block(x, -.04f, 2.56f, .12f, 1.6f + .16f * (i % 3), .13f, i % 2 ? 0x39bad4 : 0x55dcd5);
            block(x, -.08f - std::fmod(time * 1.8f + i * .4f, 1.7f), 2.63f, .074f, .22f, .035f, 0xbaffff);
            block(x, -.02f + .024f * std::sin(i * 5 + time * 4), 2.48f, .117f, .047f, .14f, 0xc3fffd);
            const float drift = std::fmod(time + i * .713f, 1.f);
            block(x, -1.78f - drift * .55f, 2.56f + drift * .13f, .038f, .086f, .038f, 0x62e6ff);
        }
        // A little plank bridge and two stone markers.
        for (int i = 0; i < 7; ++i)
            block(-1.32f + i * .2f, .075f, .72f, .183f, .099f, .65f, i % 2 ? 0xe99352 : 0xd9894f);
        for (const float z : {.42f, 1.02f})
        {
            for (const float x : {-1.29f, -.15f}) block(x, .35f, z, .07f, .35f, .07f, 0x8e4632);
            block(-.72f, .295f, z, 1.32f, .057f, .053f, 0xc07441);
        }
        for (float x : {1.34f, 1.91f})
        {
            block(x, .41f, -.3f, .34f, .41f, .34f, 0x7d8ca0);
            block(x, .49f, -.3f, .42f, .08f, .42f, 0xcecfba);
        }
        // Contact patches keep the screen-aligned sprites anchored to the ground.
        block(.37f, .01f, .71f, .94f, .01f, .32f, 0x437343);
        block(.35f, .012f, .71f, .7f, .012f, .48f, 0x437343);
        const auto tree = [&](float x, float z, float scale, R::Material tint) {
            block(x + .1f, .007f, z, .64f * scale, .007f, .59f * scale, 0x436d3d);
            const auto tier = [&](float w, float h, float y, float light) {
                const float a = scale * w, b = scale * h;
                terrain.PushBack({terrain.Size() + 1, {102},
                                  Math::AffineMatrix3F{a,0,0,x, 0,b,0,y*scale, 0,0,a,z},
                                  {light * tint.red, light * tint.green, light * tint.blue, 1}});
            };
            tier(1.02f, .63f, 0, .66f);
            tier(.82f, .57f, .61f, .83f);
            tier(.58f, .58f, 1.28f, 1.f);
        };
        tree(-1.46f, -1.4f, 1.f, {.8f,.93f,1});
        tree(-1.97f, -.42f, .65f, {1,1,.62f});
        tree(-.12f, -1.76f, .77f, {.86f,1,.79f});
        tree(1.13f, -1.56f, 1.02f, {.93f,.88f,1});
        tree(2.03f, -.6f, .6f, {.85f,.95f,.95f});
    }

    View::View(float angle, float time)
    {
        using namespace Math;
        constexpr auto right = Handedness::Right;
        constexpr auto reversed = ClipDepthRange::OneToZero;
        const auto eye = Vector3F{8 * std::sin(angle), 5, 8 * std::cos(angle)};
        camera = Orthographic(-3.55f, 3.55f, -3.994f, 3.994f, .1f, 30.f, right, reversed) *
                 LookAt(eye, Vector3F{0,.55f,0}, Vector3F{0,1,0}, right);
        pixels = Orthographic(0.f, float(Width), -float(Height), 0.f, .1f, 10.f, right, reversed);
        const auto overlay = [&](UInt64 mesh, float x, float y, float z, float scale, R::Material tint) {
            const auto v = camera * Vector4F{x,y,z,1};
            const auto u = std::round((v[0] / v[3] + 1) * (.5f * Width));
            const auto h = std::round((v[1] / v[3] - 1) * (.5f * Height));
            sprites.PushBack({sprites.Size() + 1, {mesh},
                               AffineMatrix3F{scale,0,0,u, 0,scale,0,h, 0,0,1,-1}, tint});
        };
        overlay(7401 + UInt64(time * 2) % 2, .44f, .04f, .71f, 44.f, {});
        for (unsigned i = 0; i < 9; ++i)
        {
            const float phase = time + i * 19.55f;
            overlay(7409 + (UInt64(time * 6) + i) % 2, std::cos(phase) * 1.91f,
                    1.17f + .66f * std::sin(phase * 2.21f), std::sin(phase) * 1.69f,
                    i % 3 ? 16.f : 26.f, {1,.98f,.88f,.72f + i * .03f});
        }
    }
}

#pragma once

#include <NGIN/Containers/Vector.hpp>
#include <algorithm>
#include <array>
#include <cmath>

namespace NGIN::Renderer::Woodland
{
    // One tile, two independent masks. The adjacent channels carry a
    // midrib, vein and edge light value. Interpolate those through empty
    // texels with premultiplied weights to keep the fine edges bright.
    class FoliageTile
    {
    public:
        static constexpr unsigned Side = 512, Levels = 10;
        using Pixel = std::array<unsigned char, 4>;
        using Image = NGIN::Containers::Vector<Pixel>;

        FoliageTile()
        {
            m_images[0].Reserve(Side * Side);
            for (unsigned i = 0; i < Side*Side; ++i) m_images[0].PushBack(Pixel{});
            for (int kind = 0; kind < 2; ++kind)
            {
                const bool needle = kind == 1;
                for (int i = 0; i < (needle ? 124 : 99); ++i)
                {
                    const float x = Next() * Side, y = Next() * Side;
                    const float angle = 6.2831853f * Next();
                    const float span = (needle ? 90 : 54) * (.8f + Next() * .52f);
                    const float tint = .45f + .44f * Next();
                    const auto dx = std::cos(angle), dy = std::sin(angle);
                    Leaf(kind, x, y, angle, span, 1.65f, .29f);
                    const int count = needle ? 32 : 10;
                    for (int j = 0; j < count; ++j)
                    {
                        const float t = float(j) / count;
                        const float branch = angle + (j % 2 ? -1 : 1) * (.73f + .93f * Next()) * (1 - .41f*t);
                        const float w = needle ? 1.4f + 1.4f*Next() : 5.2f + Next()*6;
                        const float h = (needle ? 24 : 30) * (.61f + .89f*Next()) * (1-.32f*t);
                        Leaf(kind, x + t*span*dx, y + t*span*dy, branch, h, w, tint*.73f + Next()*.33f);
                    }
                }
            }
            // Match the top-level cutout coverage using the alpha histogram.
            // Filter the raw pyramid, never the threshold-adjusted levels.
            for (unsigned level = 1; level < Levels; ++level)
            {
                const auto n = Side >> level;
                auto& dest = m_images[level];
                dest.Reserve(n*n);
                const auto& src = m_images[level-1];
                for (unsigned y = 0; y < n; ++y)
                    for (unsigned x = 0; x < n; ++x)
                    {
                        Pixel pixel{};
                        const auto a = 4*y*n + 2*x;
                        for (unsigned c : {0, 2})
                        {
                            unsigned alpha = 0, light = 0;
                            for (auto k : {a, a+1, a+2*n, a+2*n+1})
                            {
                                alpha += src[k][c+1];
                                light += src[k][c+1] * src[k][c];
                            }
                            pixel[c] = Byte(alpha ? light/alpha : 128);
                            pixel[c+1] = Byte((alpha + 2) / 4);
                        }
                        dest.PushBack(pixel);
                    }
            }
            for (unsigned c : {1, 3})
            {
                unsigned covered = 0;
                for (const auto& px : m_images[0]) covered += px[c] >= 128;
                for (unsigned level = 1; level < Levels; ++level)
                {
                    auto& image = m_images[level];
                    std::array<unsigned,256> histogram{};
                    for (const auto& px : image) ++histogram[px[c]];
                    const auto target = std::max(1u, covered >> (2*level));
                    unsigned cut = 256, above = 0;
                    while (cut > 1 && above < target) above += histogram[--cut];
                    for (auto& px : image) px[c] = Byte(std::min(255u, (128u * px[c]) / cut));
                }
            }
        }

        auto operator[](unsigned level) const -> const Image& { return m_images.at(level); }

    private:
        using Byte = unsigned char;
        std::array<Image, Levels> m_images;
        unsigned m_seed{75318};
        auto Next() -> float
        {
            m_seed = m_seed * 1664525u + 1013904223u;
            return float(m_seed >> 8) / 16777216;
        }
        void Leaf(int kind, float x, float y, float angle, float length, float width, float shade)
        {
            const float dx = std::cos(angle), dy = std::sin(angle);
            const float bend = (Next() - .5f) * .87f;
            for (float j = 0; j < length; j += .67f)
            {
                const float t = j / length, arch = 4*t*(1-t);
                const float extent = width * arch * (1.13f-.34f*t) * (.97f + .1f*Next());
                for (float k = -extent; k <= extent; k += .73f)
                {
                    const float d = k + bend*arch*width;
                    const int u = int(std::floor(x + dx*j - dy*d));
                    const int v = int(std::floor(y + dy*j + dx*d));
                    auto& px = m_images[0][(unsigned(v) & (Side-1))*Side + (unsigned(u) & (Side-1))];
                    const float vein = std::abs(k) < .68f || (!kind && std::abs(std::remainder(j-.69f*std::abs(k),5.f)) < .42f) ? .135f : 0;
                    const auto value = shade + vein + (k > 0 ? .05f : -.08f) + .21f*(t-.5f);
                    px[kind*2] = Byte(std::clamp(value,0.f,1.f) * 255);
                    px[kind*2+1] = 255;
                }
            }
        }
    };
}

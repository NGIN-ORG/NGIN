#pragma once

#include "Foliage.hpp"

namespace NGIN::Renderer::Woodland
{
    // Wrap in integral lattice space so the grain, fissures and litter
    // survive bilinear filtering across the tile boundaries. R = bark,
    // G = soil and stone relief, B = fallen leaf pigment, A = leaf area.
    class SurfaceTile
    {
        using Pixel = FoliageTile::Pixel;
        using Image = FoliageTile::Image;
        using Byte = unsigned char;
        static constexpr auto Side = FoliageTile::Side;
        std::array<Image, FoliageTile::Levels> m_images;

        static auto Hash(unsigned x, unsigned y) -> float
        {
            unsigned k = x * 202733u + y * 77023u + 5441u;
            k = (k ^ (k >> 16)) * 0x7feb352du;
            k = (k ^ (k >> 15)) * 0x846ca68bu;
            return float(k >> 8) / 16777216;
        }
        static auto Noise(float u, float v, unsigned nx, unsigned ny) -> float
        {
            float x = u * nx, y = v * ny;
            const auto i = unsigned(int(std::floor(x))), j = unsigned(int(std::floor(y)));
            x -= std::floor(x);
            y -= std::floor(y);
            x *= x * (3 - 2*x);
            y *= y * (3 - 2*y);
            const auto sample = [&](unsigned a, unsigned b) { return Hash(a % nx, b % ny); };
            return std::lerp(std::lerp(sample(i,j), sample(i+1,j), x),
                             std::lerp(sample(i,j+1), sample(i+1,j+1), x), y);
        }
        static auto Encode(float f) -> Byte { return Byte(std::clamp(f * 255.f, 0.f, 255.f)); }

    public:
        SurfaceTile()
        {
            auto& base = m_images[0];
            base.Reserve(Side*Side);
            for (unsigned y = 0; y < Side; ++y)
                for (unsigned x = 0; x < Side; ++x)
                {
                    float u = float(x) / Side, v = float(y) / Side;
                    float warp = Noise(u,v,8,8);
                    float grit = Hash(x,y) - .5f;
                    float w = u + .037f*warp + .009f*Noise(u,v,32,16);
                    float ridge = Noise(w,v,32,4);
                    float crack = std::min(1.f, std::abs(ridge-.52f) * 9);
                    float bark = .45f*crack + .24f*Noise(w,v,128,16) + .21f*Noise(w,v,256,32) + .17f*grit;
                    float grain = Noise(u,v,256,256);
                    float gritstone = .18f*warp + .26f*Noise(u,v,32,32) + .27f*Noise(u,v,128,128)
                                    + .29f*grain + .31f*grit;
                    base.PushBack(Pixel{Encode(bark),Encode(gritstone),0,0});
                }

            for (unsigned i = 0; i < 293; ++i)
            {
                const float angle = Hash(i,1) * 6.2831853f;
                const float dx = std::cos(angle), dy = std::sin(angle);
                const int x = int(Hash(i,2) * Side), y = int(Hash(i,3) * Side);
                const float size = 5.f + 15.f*Hash(i,4), tint = .22f + .62f*Hash(i,5);
                const float width = size * (.18f + .46f*Hash(i,6));
                for (int j = -22; j <= 22; ++j)
                    for (int k = -22; k <= 22; ++k)
                    {
                        const float t = (k*dx + j*dy) / size;
                        const float across = (j*dx - k*dy) / width + .31f*t*t;
                        const float edge = (1-t*t) * (.92f-.32f*t) * (.9f + .15f*std::cos(t*14));
                        if (std::abs(across) > edge || std::abs(t) >= 1) continue;
                        const float light = std::abs(across) < .078f ? .24f : across < 0 ? -.14f : .07f;
                        auto& px = base[((y+j) & (Side-1))*Side + ((x+k) & (Side-1))];
                        px[2] = Encode(tint + light + .085f*t);
                        px[3] = 255;
                    }
            }
            for (unsigned level = 1; level < m_images.size(); ++level)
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
                        for (unsigned c = 0; c < 4; ++c)
                            pixel[c] = Byte((src[a][c] + src[a+1][c] + src[a+2*n][c] + src[a+2*n+1][c] + 2) / 4);
                        dest.PushBack(pixel);
                    }
            }
        }

        auto operator[](unsigned level) const -> const Image& { return m_images.at(level); }
    };
}

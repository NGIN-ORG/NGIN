#include "Paint.hpp"

#include <algorithm>
#include <cmath>

namespace Moss
{
    namespace
    {
        constexpr int Area = Width * Height;
        constexpr double Tau = 6.28318530718;

        auto Hash(unsigned x) -> unsigned
        {
            x ^= x >> 16;
            x *= 0x7feb352du;
            x ^= x >> 15;
            x *= 0x846ca68bu;
            return x ^ (x >> 16);
        }

        struct Dice
        {
            unsigned seed;
            auto Next(int a, int b) -> int { return a + int(Hash(++seed) % unsigned(b - a + 1)); }
        };

        // Hex palettes use artist-facing RRGGBB, the GPU receives RGBA bytes.
        auto Pixel(unsigned rgb, unsigned alpha = 255) -> UInt32
        {
            return (rgb >> 16) | (rgb & 0xff00u) | ((rgb & 255) << 16) | (alpha << 24);
        }

        auto Mix(unsigned a, unsigned b, double t) -> unsigned
        {
            const int v = std::clamp(int(256 * t), 0, 256);
            return ((((a & 0xff00ff) * (256 - v) + (b & 0xff00ff) * v) >> 8) & 0xff00ff) |
                   ((((a & 0x00ff00) * (256 - v) + (b & 0x00ff00) * v) >> 8) & 0x00ff00);
        }

        struct Canvas
        {
            UInt32* pixels;
            int left{}, right{Width};

            void Dot(int x, int y, unsigned rgb, unsigned alpha = 255) const
            {
                if (x >= left && x < right && y >= 0 && y < Height) pixels[y * Width + x] = Pixel(rgb, alpha);
            }

            void Box(int x, int y, int w, int h, unsigned rgb, unsigned alpha = 255) const
            {
                const int lo = std::max(x, left), hi = std::min(x + w, right);
                if (lo >= hi) return;
                for (int j = std::max(y, 0); j < std::min(y + h, Height); ++j)
                    std::fill(pixels + j * Width + lo, pixels + j * Width + hi, Pixel(rgb, alpha));
            }

            void Line(int x, int y, int u, int v, int width, unsigned rgb) const
            {
                const int n = std::max({std::abs(u - x), std::abs(v - y), 1});
                for (int i = 0; i <= n; ++i)
                    Box(x + (u - x) * i / n - width / 2, y + (v - y) * i / n - width / 2, width, width, rgb);
            }

            void Oval(int cx, int cy, int a, int b, unsigned rgb, int alpha = 255) const
            {
                for (int i = -b; i <= b; ++i)
                {
                    const int r = int(a * std::sqrt(1. - i * i / double(b * b)));
                    Box(cx - r, cy + i, 2 * r + 1, 1, rgb, alpha);
                }
            }

            void Pine(Dice& rng, int x, int top, int height, unsigned dark, unsigned bright) const
            {
                const int w = std::max(1, height / 37);
                Box(x - w / 2, top, w, height, dark);
                const int size = rng.Next(14, 25);
                for (int y = height * 8 / 10; y > 0; y -= std::max(4, height / 14))
                {
                    const int radius = y * size / 100 + rng.Next(0, std::max(1, y / 22));
                    const int tilt = rng.Next(-2, 2);
                    for (int dir : {-1, 1})
                        for (int i = 0; i <= radius; ++i)
                        {
                            const int length = std::max(2, (radius - i) * 3 / 4 + rng.Next(0, std::max(1, height / 32)));
                            const int v = top + y + i * (9 + tilt) / 11;
                            const int u = x + dir * i;
                            Box(u, v - length, 1, length + rng.Next(0, 3), dark);
                            Box(u, v - length, 1, rng.Next(2, 5), bright);
                            if (height > 90 && i && i % 4 == 0)
                            {
                                const int w = rng.Next(2, std::max(3, height / 29));
                                Oval(u, v, w + 1, w, dark);
                                Oval(u + dir * 2, v - w, w, std::max(1, w - 2), bright);
                                Line(u, v + 1, u + dir * 4, v + w + 3, 2, dark);
                            }
                        }
                }
            }

            void Sky() const
            {
                Dice rng{551};
                for (int y = 0; y < Height; ++y)
                    for (int x = 0; x < Width; ++x)
                    {
                        const int u = x - 268, v = y - 65;
                        const double r = std::sqrt(double(u * u + v * v));
                        const auto blue = Mix(0x237799, 0xffc788, y / 151.);
                        Dot(x, y, Mix(blue, 0xffcb70, .91 * std::exp(-r * r / 6400.) + rng.Next(-1, 1) * .012));
                    }
                Oval(268, 65, 20, 20, 0xffdf8a);
                Oval(268, 65, 18, 18, 0xfff8cf);
                for (int i = 0; i < 80; ++i)
                {
                    int x = rng.Next(0, Width), y = rng.Next(15, 105);
                    const auto c = Mix(0xffe6b9, 0xfff8cf, rng.Next(0, 9) * .1);
                    for (int j = 0; j < 5; ++j)
                        Box(x + rng.Next(-16, 16), y + rng.Next(0, 5), rng.Next(9, 56), rng.Next(1, 2), c);
                }
                for (int k = 0; k < 2; ++k)
                    for (int x = 0; x < Width; ++x)
                    {
                        const double t = x + k * 311;
                        const int y = int(105 + k * 30 + 24 * std::sin(t / 41) + 10 * std::sin(t / 14) +
                                          3 * std::cos(t / 6) + rng.Next(0, 2));
                        const unsigned color = k ? 0x699ea1 : 0x99b3ae;
                        for (int j = y; j < Height; ++j)
                            Dot(x, j, Mix(color, 0xc3e1c4, (j - y) / 74.));
                    }
                for (int i = 0; i < 9; ++i)
                {
                    const int x = rng.Next(177, 238), y = rng.Next(45, 80);
                    Line(x - 3, y - 1, x, y + 1, 1, 0x4d7884);
                    Line(x, y + 1, x + 3, y - 1, 1, 0x4d7884);
                }
            }

            void Ridge(int layer) const
            {
                Dice rng{371u + unsigned(layer)};
                for (int x = 0; x < Width; x += rng.Next(5, 15))
                {
                    const int h = rng.Next(40, 100) + layer * 10;
                    const int y = int(191 + 17 * std::cos(x / 60.) + 31 * std::sin(x / 96. + layer));
                    const unsigned c = layer == 1 ? 0x579695 : 0x286875;
                    Pine(rng, x, y + 28 - h, h + 18, c, Mix(c, 0xa2e7af, .19));
                    Oval(x, y + 2, 33, 18, c);
                    Box(x - 21, y, 42, Height, c);
                }
                if (layer == 1) return;
                for (int i = 0; i < 18; ++i)
                {
                    int x = i * 100 + rng.Next(-27, 27);
                    if (std::abs(x - 268) < 60) x += x > 268 ? 45 : -45;
                    Pine(rng, x, rng.Next(-85, 49), 294, 0x205261, 0x357675);
                }
            }

            // Boughs alternate skylit crowns with a deep, irregular underside.
            void Crown(Dice& rng, int x, int y, int size, bool warm) const
            {
                const unsigned base = warm ? 0xa84132 : 0x103044;
                const unsigned mid = warm ? 0xea792a : 0x155053;
                const unsigned rim = warm ? 0xffc241 : 0x3e8563;
                for (int i = 0; i < 36; ++i)
                {
                    const int dx = rng.Next(-size, size);
                    const int dy = rng.Next(-size / 3, size / 3);
                    const int r = rng.Next(5, 13);
                    Oval(x + dx, y + dy, r * 2, r, base);
                    Oval(x + dx + 2, y + dy - 4, r + 4, r - 2, mid);
                    for (int k = 0; k < 24; ++k)
                    {
                        const int a = x + dx + rng.Next(-r - 3, r + 3), b = y + dy + rng.Next(-r - 5, r + 4);
                        const unsigned tint = b < y + dy - r / 2 ? rim : (k % 2 ? base : mid);
                        Box(a, b, rng.Next(1, 4), rng.Next(1, 2), tint);
                    }
                }
            }

            void Oak(Dice& rng, int x, int y, int size) const
            {
                const int tilt = rng.Next(-15, 18);
                for (int i = 0; i < 10; ++i)
                {
                    const int sign = (i % 2 ? 1 : -1);
                    const int base = rng.Next(34, 119), n = rng.Next(31, 98) * sign;
                    Line(x, base, x + n * 2 / 3, base - 16, 9, 0x122937);
                    Line(x + n * 2 / 3, base - 16, x + n, base - 49, 5, 0x143439);
                    if (i < 5)
                    {
                        const int len = rng.Next(24, 75);
                        for (int k = 0; k < len; ++k)
                        {
                            const int u = x + n * 2 / 3 + int(2 * std::sin(k * .13));
                            Dot(u, base - 14 + k, 0x28514a);
                            if (k % 6 == 0) Oval(u + (k % 12 ? 2 : -2), base - 11 + k, 2, 3, 0x50844f);
                        }
                    }
                    Crown(rng, x + n, base - 67, 28, i == 2 && x > 200);
                }
                for (int j = 0; j <= y; ++j)
                {
                    const int center = x + tilt * (y - j) / y + int(std::sin(j * .044) * 5);
                    const int r = size + j / 24 + std::max(0, j - y + 38);
                    const int l = center - r;
                    Box(l, j, 2 * r, 1, 0x152636);
                    for (int i = 0; i < 2 * r; ++i)
                    {
                        const int k = i + int(1.8 * std::cos(j / 13. + i / 6.));
                        const auto code = Hash(unsigned((k + 7) / 4));
                        const int distance = x > 256 ? i : 2 * r - i;
                        auto c = Mix(0x111f34, 0x385454, (code % 12) / 17.);
                        if (distance < 8) c = Mix(c, 0xb07c45, .35);
                        if (distance <= 2 && j % 19 > 4) c = 0xffbe5b;
                        Dot(l + i, j, c);
                    }
                }
                for (int i = 0; i < 27; ++i)
                {
                    const int u = x + rng.Next(-size - 3, size + 3), v = rng.Next(26, y);
                    Box(u, v, rng.Next(2, 6), 1, 0x1d2634);
                    if (i % 5 == 0) Oval(u, v + 1, 4, 2, 0x8c4c33);
                }
                Crown(rng, x, 0, 52, false);
                if (x > 212) Crown(rng, x - 74, 36, 33, true);
            }

            void Woods() const
            {
                Dice rng{853};
                for (int x = 20; x < Width; x += rng.Next(338, 442))
                {
                    Oak(rng, x, 238, rng.Next(13, 23));
                    Pine(rng, x + 127, 71, 173, 0x1f5559, 0x367061);
                }
                for (int x = 0; x < Width; x += rng.Next(4, 9))
                {
                    const int y = 190 + int(16 * std::sin(x * .046)) + rng.Next(-4, 5);
                    Oval(x, y, rng.Next(9, 22), 11, 0x17424a);
                    Box(x - 8, y, 16, Height, 0x17424a);
                    Fern(rng, x, y - 3, 16, 0x17424a, 0x296153);
                }
            }

            void Fern(Dice& rng, int x, int y, int size, unsigned dark, unsigned light) const
            {
                for (int i = 0; i < 9; ++i)
                {
                    const int reach = rng.Next(-size, size), h = rng.Next(size / 3, size);
                    for (int j = 0; j <= h; ++j)
                    {
                        const int w = std::max(1, std::min(j, h - j) / 3);
                        const int u = x + j * j * reach / (h * h);
                        Box(u - w, y - j, w * 2, 1, i < 4 ? dark : light);
                        Dot(u, y - j, dark);
                    }
                }
            }

            void Verge() const
            {
                Dice rng{243};
                for (int i = 0; i < 120; ++i)
                {
                    const int x = rng.Next(0, Width);
                    const int h = 25 + int(18 * std::cos(x * .026));
                    Fern(rng, x, Height + 7, rng.Next(h, h + 28), 0x0c192a, 0x0b2533);
                }
            }

            void Grass(Dice& rng, int x, int y) const
            {
                const int h = rng.Next(2, 8);
                Line(x, y, x + rng.Next(-3, 3), y - h, 1, rng.Next(0, 3) ? 0x65a343 : 0xa9d745);
                if (!rng.Next(0, 16))
                {
                    const int bud = y - rng.Next(7, 15);
                    Line(x, y, x, bud, 1, 0x669758);
                    const unsigned c = rng.Next(0, 1) ? 0xfff2ae : 0xff825e;
                    Box(x - 2, bud, 5, 1, c);
                    Box(x, bud - 2, 1, 4, c);
                    Dot(x, bud, 0xffbd3f);
                }
            }

            void Shrine(int x, int y) const
            {
                for (int s : {-1, 1})
                {
                    Box(x + s * 18 - 3, y - 45, 7, 46, 0x38212b);
                    Box(x + s * 18 - 2, y - 45, 3, 46, 0xa74d2d);
                    Line(x - 2, y - 63, x + s * 32, y - 42, 8, 0x251d31);
                    Line(x, y - 64, x + s * 31, y - 44, 4, 0xe5752d);
                }
                Box(x - 25, y - 44, 51, 6, 0x69312e);
                Box(x - 26, y - 44, 53, 2, 0xef9b44);
                Box(x - 4, y - 40, 9, 14, 0x251d31);
                Box(x - 3, y - 38, 7, 9, 0xffb13b);
                Box(x - 1, y - 38, 3, 8, 0xffef99);
            }

            void TileAt(const Level& level, int tx, int ty) const
            {
                const char tile = level.Get(tx, ty);
                Dice rng{Hash(unsigned(tx + ty * Columns))};
                const int x = tx * Tile, y = ty * Tile;
                if (tile == '#' || tile == '/' || tile == '\\')
                {
                    const char above = level.Get(tx, ty - 1);
                    const bool moss = above != '#' && above != '/' && above != '\\';
                    for (int i = 0; i < Tile; ++i)
                    {
                        const int ledge = tile == '/' ? Tile - i - 1 : tile == '\\' ? i : 0;
                        for (int j = ledge; j < Tile; ++j)
                        {
                            const int u = x + i, v = y + j;
                            const int a = (u + int(std::sin(v * .23) * 2) + ty * 2) / 11;
                            const int b = (v + int(std::sin(u * .29) * 3) + a % 3) / 8;
                            const unsigned n = Hash(unsigned(a + 281 * b));
                            auto c = Mix(0x1a1b32, 0x5e3340, (n % 23) * .036);
                            const int surface = (v + int(std::sin(u * .29) * 3) + a % 3) % 8;
                            if (surface == 0) c = Mix(c, 0x8e4a42, .28);
                            if (surface == 7) c = Mix(c, 0x151932, .51);
                            if (Hash(u + 15u * v) % 11 == 0) c = Mix(c, 0x90614b, .17);
                            Dot(x + i, y + j, c);
                        }
                        if (!moss) continue;
                        const int top = y + ledge;
                        Box(x + i, top, 1, rng.Next(4, 9), 0x743c2e);
                        Box(x + i, top, 1, rng.Next(3, 6), 0x2a713f);
                        Box(x + i, top, 1, rng.Next(2, 4), 0x78b334);
                        Dot(x + i, top, 0xcce359);
                        Grass(rng, x + i, top);
                    }
                    if (moss && tile == '#')
                    {
                        if (rng.Next(0, 3) == 0) Fern(rng, x + 5, y, 17, 0x22654a, 0x4a9a48);
                        if (rng.Next(0, 4) == 0)
                            for (int i = 0; i < 3; ++i)
                            {
                                const int cx = x + rng.Next(2, 14), cy = y - rng.Next(4, 9);
                                Box(cx, cy, 2, y - cy, 0xffe2b1);
                                Oval(cx, cy, 4, 2, 0xcf3a30);
                                Box(cx - 2, cy - 1, 3, 1, 0xffb765);
                            }
                        if (rng.Next(0, 2) == 0)
                        {
                            int u = x + 9;
                            const int n = rng.Next(8, 27);
                            for (int i = 3; i < n; ++i)
                            {
                                u += rng.Next(-1, 1);
                                Dot(u, y + i, 0x377742);
                                if (i % 5 == 0) Oval(u + 1, y + i, 2, 2, 0x5b9c3d);
                            }
                        }
                    }
                }
                else if (tile == '=')
                {
                    Box(x, y, 16, 6, 0x342131);
                    Box(x, y + 1, 16, 3, 0xa85c33);
                    Box(x, y, 16, 2, 0xdbc05c);
                    Box(x + 2, y + 2, 1, 3, 0x744338);
                    Box(x + 11, y + 3, 4, 1, 0x794635);
                    if (level.Get(tx - 1, ty) != '=') Line(x + 3, y + 3, x + 17, y + 14, 3, 0x4a2d2b);
                    if (level.Get(tx + 1, ty) != '=') Line(x + 13, y + 3, x - 1, y + 14, 3, 0x4a2d2b);
                    if (tx % 2 == 0)
                    {
                        Box(x + 1, y - 1, 3, 8, 0x3b3426);
                        Box(x + 2, y - 1, 1, 8, 0xeec55a);
                    }
                    if (tx % 2) for (int i = 0; i < 7; ++i) Grass(rng, x + i + 2, y);
                }
                else if (tile == '^')
                    for (int i = 0; i < 16; i += 5)
                    {
                        int h = rng.Next(8, 11);
                        for (int j = 0; j < h; ++j)
                            Box(x + i + j / 5 - j / 4, y + Tile - h + j, 1 + j / 2, 1, j < 3 ? 0xffb194 : 0xcd3053);
                    }
                else if (tile == 'C')
                {
                    Box(x + 6, y - 15, 4, 31, 0x42353c);
                    Box(x + 8, y - 15, 2, 30, 0xae6742);
                    Box(x + 1, y - 24, 14, 4, 0x2a2435);
                    Box(x + 3, y - 20, 10, 12, 0x263645);
                    Box(x + 5, y - 19, 6, 8, 0x64dbc1);
                }
                else if (tile == 'H') Shrine(x + 8, y + 16);
            }
        };
    }

    Scenery::Scenery(const Level& level)
    {
        m_pixels.Reserve(Planes * Area);
        for (int i = 0; i < Planes * Area; ++i) m_pixels.PushBack(0);
        Canvas{m_pixels.data()}.Sky();
        Canvas{m_pixels.data() + Area}.Ridge(1);
        Canvas{m_pixels.data() + 2 * Area}.Ridge(2);
        Canvas{m_pixels.data() + 3 * Area}.Woods();
        Canvas{m_pixels.data() + 6 * Area}.Verge();
        Ground(level, 0, Width);
    }

    void Scenery::Ground(const Level& level, int begin, int end)
    {
        Canvas tiles{m_pixels.data() + 4 * Area, begin, end};
        tiles.Box(begin, 0, end - begin, Height, 0, 0);
        // Paint from bottom to top so hanging moss overlaps the lower stones.
        for (int y = Rows - 1; y >= 0; --y)
            for (int x = std::max(0, begin / Tile - 3); x < std::min(Columns, end / Tile + 3); ++x)
                tiles.TileAt(level, x, y);

        Canvas normals{m_pixels.data() + 5 * Area};
        const auto height = [&](int x, int y) {
            const UInt32 c = tiles.pixels[std::clamp(y, 0, Height - 1) * Width + std::clamp(x, 0, Width - 1)];
            return c ? 18 + int((c & 255) + ((c >> 8) & 255)) / 5 : 0;
        };
        for (int y = 0; y < Height; ++y)
            for (int x = std::max(0, begin - 1); x < std::min(end + 1, Width); ++x)
            {
                const int dx = height(x - 1, y) - height(x + 1, y), dy = height(x, y - 1) - height(x, y + 1);
                const unsigned r = std::clamp(128 + dx * 2, 0, 255), g = std::clamp(128 + dy * 2, 0, 255);
                const char tile = level.Get(x / Tile, y / Tile);
                const bool solid = tile == '#' || (tile == '=' && y % Tile < 6) ||
                    (tile == '/' && y % Tile >= Tile - x % Tile - 1) || (tile == '\\' && y % Tile >= x % Tile);
                normals.Dot(x, y, (r << 16) | (g << 8) | 212, solid ? 255 : 0);
            }
    }

    void Scenery::Repaint(const Level& level, const Level& previous)
    {
        for (int n = 0; n < Columns / Chunk; ++n)
            if (level.strips[n] != previous.strips[n])
                Ground(level, std::max(0, n * Chunk * Tile - 48), std::min(Width, (n + 1) * Chunk * Tile + 48));
    }
}

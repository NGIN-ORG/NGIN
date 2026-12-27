// Original sprite art for Mosslight. Rebuild the cook inputs when changing
// this palette or the silhouettes. The game never runs this authoring tool.
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <stdexcept>
#include <string_view>

namespace
{
    constexpr int W = 160, H = 84, CellW = 40, CellH = 28;
    constexpr unsigned Ink = 0x321f39, Tail = 0xd54429, Orange = 0xff7629;
    constexpr unsigned Gold = 0xffb637, White = 0xfff0cc, Dark = 0x863034;
    unsigned pixels[H][W]{};
    int left{}, top{};

    void Dot(int x, int y, unsigned color)
    {
        if (x < 2 || x >= CellW - 2 || y < 2 || y >= CellH - 2) throw std::runtime_error("Sprite padding");
        pixels[top + y][left + x] = color;
    }

    void Fill(int x, int y, int w, int h, unsigned color)
    {
        for (int j = 0; j < h; ++j)
            for (int i = 0; i < w; ++i) Dot(x + i, y + j, color);
    }

    void Fox(int pose)
    {
        // Pivot at (22,25), tail follows through opposite the forepaws.
        constexpr int bob[]{0, -1, 0, -2, -1, 0, -2, -1};
        const int lift = bob[pose];
        const int reach = pose >= 2 && pose < 6 ? (pose - 2) : 0;
        constexpr int back[]{0, -4, 1, 3}, front[]{0, 3, 0, -3};
        const int hind = pose == 6 ? -3 : back[reach];
        const int paw = pose == 7 ? -1 : front[reach];
        for (int i = 0; i < 15; ++i)
        {
            const int wave = (pose == 1 || pose == 4 || pose == 7 ? i / 5 : 0);
            const int y = 17 + lift - i * i / 24 + wave;
            const int r = std::min({(i + 2) / 2, 4, (17 - i) / 2});
            Fill(17 - i, y - r, 1, r * 2 + 1, Ink);
            Fill(17 - i, y - r + 1, 1, r * 2 - 1, i >= 10 ? White : Orange);
            Dot(17 - i, y + r - 1, i >= 9 ? 0xf3be91 : Tail);
            if (r > 2) Dot(17 - i, y - r + 1, i >= 9 ? White : Gold);
        }
        const int foot = pose == 6 ? 21 : pose == 7 ? 23 : 24;
        Fill(15 + hind, 18 + lift, 4, foot - 18 - lift, Dark);
        Fill(15 + hind, foot - 1, 5, 2, Ink);
        Fill(25 + paw, 18 + lift, 3, foot - 18 - lift, Dark);
        Fill(25 + paw, foot - 1, 4, 2, Ink);
        Fill(14, 15 + lift, 14, 6, Ink);
        Fill(15, 14 + lift, 12, 8, Ink);
        Fill(15, 15 + lift, 12, 5, Tail);
        Fill(16, 14 + lift, 11, 4, Orange);
        Fill(21, 17 + lift, 6, 4, White);
        Fill(18 - hind, 19 + lift, 3, 4, Orange);
        Fill(18 - hind, 22 + lift, 4, 2, Ink);

        constexpr std::string_view head[]{
            "xx         xx   ",
            "xox       xox   ",
            "xgox     xogx   ",
            "xrooxxxxxoorx   ",
            "xrooggggggorx   ",
            "xrooooooooogx   ",
            "xooooooooxxox   ",
            "xoooccoooxwocx  ",
            " xoccwwooxxccxx ",
            "xxccwwwwwccwwxx ",
            " xccwwwwwwwwxx  ",
            "  xrrccwwwxx    ",
            "  xbbbbbbbx     ",
            "   xtttttx      "};
        constexpr std::string_view keys = "xogrcwbt";
        constexpr unsigned colors[]{Ink, Orange, Gold, Tail, 0xfbc390, White, 0x08777a, 0x4bfaca};
        int y = 4 + lift;
        for (auto line : head)
        {
            int x = 20;
            for (char c : line)
            {
                if (c != ' ') Dot(x, y, colors[keys.find(c)]);
                ++x;
            }
            ++y;
        }
        // Windward scarf ends.
        for (int i = 0; i < 10; ++i)
        {
            const int cy = 16 + lift - i / 3 - (pose % 2 ? i / 5 : 0);
            Fill(23 - i, cy, 1, 3, Ink);
            Dot(23 - i, cy, 0x4bfaca);
            Dot(23 - i, cy + 1, 0x08777a);
        }
    }

    void Ember(int pose)
    {
        for (int y = -5; y <= 5; ++y)
        {
            const int half = (5 - std::abs(y)) * (pose ? 2 : 3) / 4;
            Fill(20 - half, 14 + y, half * 2 + 1, 1, 0xff963a);
            Fill(20, 14 + y, half + 1, 1, 0xffdc5c);
            if (std::abs(y) < 3) Fill(19, 14 + y, 2, 1, 0xfffee1);
        }
        const int wing = pose ? -2 : 1;
        for (int n : {-1, 1})
            for (int i = 0; i < 5; ++i)
                Fill(20 + (4 + i) * n, 12 + wing - i / 2, 1, i == 4 ? 1 : 2, 0xfff2ab);
    }

    void Write(int index, int px, int py, const std::filesystem::path& out)
    {
        // Trim exactly to the nonempty pixels. Keep the untrimmed foot
        // pivot fixed across frames and extrude one texel into each gutter.
        int x0 = CellW, x1 = 0, y0 = CellH, y1 = 0;
        for (int y = 0; y < CellH; ++y)
            for (int x = 0; x < CellW; ++x)
                if (pixels[top + y][left + x])
                {
                    x0 = std::min(x0, x); x1 = std::max(x1, x);
                    y0 = std::min(y0, y); y1 = std::max(y1, y);
                }
        for (int y = y0 - 1; y <= y1 + 1; ++y)
            for (int x = x0 - 1; x <= x1 + 1; ++x)
                pixels[top + y][left + x] = pixels[top + std::clamp(y, y0, y1)][left + std::clamp(x, x0, x1)];
        std::ofstream file(out / ("sprite-" + std::to_string(index) + ".asset.json"), std::ios::binary);
        file << std::setprecision(9) << "{\n  \"version\": 1, \"id\": " << 7401 + index
             << ", \"kind\": \"mesh\", \"texture\": 7400,\n  \"vertices\": [\n";
        const auto vertex = [&](int x, int y, bool last = false) {
            file << "    " << (x - px) / 16. << ", " << (py - y) / 16. << ", 0, "
                 << double(left + x) / W << ", " << double(top + y) / H << (last ? "\n" : ",\n");
        };
        vertex(x0, y1 + 1); vertex(x1 + 1, y1 + 1); vertex(x1 + 1, y0); vertex(x0, y0, true);
        file << "  ],\n  \"indices\": [0,1,2, 0,2,3]\n}\n";
        if (!file) throw std::runtime_error("Cannot write sprite mesh");
    }
}

int main(int argc, char** argv)
{
    if (argc != 2) throw std::runtime_error("Supply an output directory");
    const std::filesystem::path out(argv[1]);
    for (int i = 0; i < 10; ++i)
    {
        left = i % 4 * CellW; top = i / 4 * CellH;
        if (i < 8) Fox(i);
        else Ember(i - 8);
        Write(i, i < 8 ? 22 : 20, i < 8 ? 25 : 14, out);
    }
    std::ofstream page(out / "fox.asset.json", std::ios::binary);
    page << "{\n  \"version\": 1, \"id\": 7400, \"kind\": \"rgba8\", \"width\": " << W
         << ", \"height\": " << H << ",\n  \"rgba8\": [";
    bool first = true;
    for (const auto& row : pixels)
    {
        for (const auto rgb : row)
        {
            if (!first) page << ',';
            first = false;
            const int alpha = !rgb ? 0 : rgb == 0xfff2ab ? 175 : 255;
            page << (rgb >> 16) << ',' << ((rgb >> 8) & 255) << ',' << (rgb & 255) << ',' << alpha;
        }
        page << '\n';
    }
    page << "  ]\n}\n";
    if (!page) throw std::runtime_error("Cannot write atlas");
}

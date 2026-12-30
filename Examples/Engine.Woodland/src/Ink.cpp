#include "Ink.hpp"

#include <format>

namespace Moss
{
    namespace
    {
        using Glyph = std::array<unsigned, 7>;
        constexpr std::string_view Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789/.-:";
        constexpr Glyph Font[]{
            {14,17,17,31,17,17,17}, {30,17,17,30,17,17,30}, {15,16,16,16,16,16,15},
            {30,17,17,17,17,17,30}, {31,16,16,30,16,16,31}, {31,16,16,30,16,16,16},
            {15,16,16,23,17,17,15}, {17,17,17,31,17,17,17}, {14,4,4,4,4,4,14},
            {7,2,2,2,2,18,12}, {17,18,20,24,20,18,17}, {16,16,16,16,16,16,31},
            {17,27,21,21,17,17,17}, {17,25,25,21,19,19,17}, {14,17,17,17,17,17,14},
            {30,17,17,30,16,16,16}, {14,17,17,17,21,18,13}, {30,17,17,30,20,18,17},
            {15,16,16,14,1,1,30}, {31,4,4,4,4,4,4}, {17,17,17,17,17,17,14},
            {17,17,17,17,17,10,4}, {17,17,17,21,21,27,17}, {17,17,10,4,10,17,17},
            {17,17,10,4,4,4,4}, {31,1,2,4,8,16,31},
            {14,17,19,21,25,17,14}, {4,12,4,4,4,4,14}, {14,17,1,6,8,16,31},
            {30,1,1,14,1,1,30}, {2,6,10,18,31,2,2}, {31,16,16,30,1,1,30},
            {14,16,16,30,17,17,14}, {31,1,2,4,8,8,8}, {14,17,17,14,17,17,14},
            {14,17,17,15,1,1,14}, {1,1,2,4,8,16,16}, {0,0,0,0,0,6,6},
            {0,0,0,14,0,0,0}, {0,6,6,0,6,6,0}
        };
        static_assert(std::size(Font) == Alphabet.size());
        constexpr unsigned Paper = 0xfff0ce, Mint = 0x7ce0bb, Gold = 0xffcc66, Night = 0x0d1d2b;
    }

    void Ink::Box(int x, int y, int w, int h, unsigned rgb, unsigned alpha)
    {
        const int x0 = std::max(0, x), y0 = std::max(0, y);
        const int x1 = std::min(m_w, x + w), y1 = std::min(m_h, y + h);
        if (x1 > x0 && y1 > y0) m_marks.PushBack({x0, y0, x1 - x0, y1 - y0, rgb | (alpha << 24)});
    }

    void Ink::Card(int x, int y, int w, int h)
    {
        Box(x + 2, y + h, w - 4, 2, Night, 92);
        Box(x, y + 2, w, h - 4, Night, 222);
        Box(x + 2, y, w - 4, 2, Night, 222);
        Box(x + 2, y + h - 2, w - 4, 2, Night, 222);
        Box(x + 3, y, w - 6, 1, Mint, 85);
    }

    void Ink::Label(int x, int y, std::string_view text, unsigned color, int scale)
    {
        for (const char c : text)
        {
            const auto glyph = Alphabet.find(c);
            if (glyph != std::string_view::npos)
                for (int j = 0; j < 7; ++j)
                {
                    const auto bits = Font[glyph][j];
                    int start = -1;
                    for (int i = 0; i <= 5; ++i)
                    {
                        if (i < 5 && (bits & (16u >> i)))
                        {
                            if (start < 0) start = i;
                        }
                        else if (start >= 0)
                        {
                            Box(x + start * scale, y + j * scale, (i - start) * scale, scale, color);
                            start = -1;
                        }
                    }
                }
            x += 6 * scale;
        }
    }

    void Ink::Draw(const Game& game, const Level& level, const Screen& view)
    {
        m_marks.Clear();
        const auto camera = view.camera;
        m_w = camera.width; m_h = camera.height;
        const int x = camera.x, y = camera.y;
        const auto center = [&](int row, std::string_view label, unsigned color, int scale = 1) {
            Label((m_w - int(label.size()) * scale * 6) / 2, row, label, color, scale);
        };
        const auto banner = [&](std::string_view text) {
            const int w = int(text.size()) * 6 + 22;
            Card((m_w - w) / 2, m_h - 29, w, 19);
            center(m_h - 23, text, Paper);
        };

        const auto ferry = [&](int u, int v) {
            u -= x;
            v -= y;
            Box(u - 24, v, 48, 7, 0x2d2330);
            Box(u - 22, v + 1, 44, 4, 0xcd7340);
            Box(u - 23, v, 46, 1, 0xffd173);
            Box(u - 12, v + 7, 24, 2, 0x36253a);
            for (int d : {-1, 1})
            {
                Box(u + d * 17 - 2, v, 4, 7, Mint);
                Box(u + d * 17 - 1, v + 1, 2, 5, Paper);
            }
        };
        if (view.editing)
        {
            for (int j = 0; j < Rows; ++j)
                for (int i = x / Tile; i <= (x + m_w) / Tile; ++i)
                    if (level.Get(i, j) == '~') ferry(i * Tile + 8, j * Tile);
            constexpr std::string_view names[]{"ROCK","BRANCH","RAMP UP","RAMP DOWN","THORNS","FERRY",
                                                "EMBER","LANTERN","FOX","SHRINE","ERASE"};
            const auto text = std::format("BRUSH  {:02}   {}", Brushes.find(view.tile) + 1, names[Brushes.find(view.tile)]);
            const auto pos = std::format("X {:03}  Y {:02}", view.brush.x, view.brush.y);
            if (!view.hidden)
            {
                Card(7, 6, 142, 20);
                Label(14, 13, text, Gold);
                Card(m_w - 94, 6, 87, 20);
                Label(m_w - 84, 13, pos, Paper);
            }
            if (view.brush.x < 0 || view.brush.y < 0) return;
            const int a = view.brush.x * Tile - x, b = view.brush.y * Tile - y;
            Box(a, b, Tile, Tile, Mint, 77);
            for (int n : {0, 15})
            {
                Box(a + n, b, 1, Tile, Paper);
                Box(a, b + n, Tile, 1, Paper);
            }
            if (!view.message.empty()) banner(view.message);
            else if (!view.hidden) banner(view.pad ? "LB RB BRUSH   A PAINT   B ERASE   BACK PLAY" :
                                   "Q E BRUSH   Z Y UNDO REDO   F5 SAVE   TAB PLAY");
            return;
        }

        for (auto p : game.Ledges()) ferry(p.x + game.Offset(), p.y);
        // A sparse, deterministic drift of pollen and the active event bursts.
        for (int i = 0; i < 80; ++i)
        {
            const double phase = game.Time() * .012 + i * 4.27;
            int u = (i * 311 + int(1400 + std::sin(phase * .43) * 11) - x / 2) % 591;
            int v = 31 + (i * 43) % 174 + int(6 * std::sin(phase)) - y;
            const int a = int(95 * (1 + std::cos(phase * .79)));
            Box(u - 1, v - 1, 3, 3, 0xffbd36, a / 3);
            Box(u, v, 1, 1, 0xfffbab, a);
        }
        for (const auto& m : game.Particles())
            if (m.life > 0) Box(m.x / 64 - x, m.y / 64 - y, 2, 2, m.color, std::min(255, m.life * 16));
        if (view.hidden) return;
        const auto& hero = game.Hero();
        Card(10, 10, 88, 30);
        for (int i = -7; i <= 7; ++i)
        {
            const int r = (7 - std::abs(i)) * 2 / 3;
            Box(23 - r, 25 + i, 2 * r + 1, 1, Gold);
            Box(23 - r, 25 + i, r + 1, 1, i < 1 ? Paper : 0xf59940);
        }
        Label(36, 16, std::format("{:02} / {:02}",game.Count(),game.Embers().Size()), Paper);
        for (int i = 0; i < 10; ++i)
        {
            const bool filled = game.Count() * 10 >= int(game.Embers().Size()) * (i + 1);
            Box(36 + 5 * i, 29, 4, 3, filled ? Gold : 0x405257);
        }
        Card(m_w - 82, 10, 72, 19);
        Label(m_w - 75, 16, view.hosted ? "ESC  EDIT" : view.pad ? "BACK EDIT" : "TAB  EDIT", Mint);

        if (hero.won || view.paused)
        {
            Box(0, 0, m_w, m_h, Night, 93);
            const int mid = m_h / 2;
            Card(m_w / 2 - 127, mid - 42, 254, 84);
            center(mid - 29, hero.won ? "THE SHRINE AWAKES" : "MOSSLIGHT", Gold, 2);
            center(mid - 3, hero.won ? std::format("{} EMBERS   {} FALLS", game.Count(), hero.deaths) :
                                      (view.hosted ? "PAUSED" : view.muted ? "PAUSED     M SOUND OFF" : "PAUSED     M SOUND ON"), Mint);
            center(mid + 19, hero.won ? (view.pad ? "Y  PLAY AGAIN" : "R  PLAY AGAIN") :
                                        (view.hosted ? "F7 RESUME   F6 STEP   ESC STOP" :
                                         view.pad ? "START RESUME    Y RESTART" : "P RESUME   R RESTART   ESC EXIT"), Paper);
        }
        else if (!view.message.empty()) banner(view.message);
        else if (hero.hint) banner("BRING EVERY EMBER TO THE SHRINE");
        else if (hero.flash) banner(hero.checkpoint < 0 ? "BACK AT THE OLD OAK" : "BACK AT THE LANTERN");
        else if (game.Time() < 500 && hero.foot.x < 175)
            banner(view.hosted ? "A D MOVE    SPACE JUMP    F7 PAUSE    R RESTART" :
                   view.pad ? "STICK MOVE    A JUMP    START PAUSE" : "A D MOVE    SPACE JUMP    P PAUSE    R RESTART");
    }
}

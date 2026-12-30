#pragma once
#include "Canvas.hpp"
#include "Session.hpp"
#include "Preview.hpp"

namespace Flux
{
    inline Preview s_preview;

    inline bool Timeline(const SDK::Frame& f, Session& s)
    {
        Canvas c{f};
        const auto w = f.width, h = f.height;
        if (w < 305 || h < 265)
        {
            c.Text(12, 10, "Enlarge the effects preview", Muted);
            return false;
        }
        const auto& p = s.Display();
        const auto selected = s.Index();
        const auto duration = float(p.duration);
        const auto count = std::min(p.emitters.size(), std::size_t(std::clamp(int((h - 256) / 39), 1, 6)));
        s.first = std::min(s.first, p.emitters.size() - count);
        if (s.first > selected) s.first = selected;
        if (s.first + count <= selected) s.first = selected + 1 - count;
        const float top = 40, row = 39, transport = h - count * row - 72, rail = transport + 39;
        const float left = w > 520 ? 163 : 124, span = w - left - 14;
        const auto tickAt = [&] { return int(std::round(duration * std::clamp((f.x - left) / span, 0.f, 1.f))); };
        const auto xAt = [&](U32 t) { return left + span * t / duration; };

        c.Box(0, 0, w, h, Plate);
        c.Text(14, 12, "Preview");
        if (w > 546) c.Text(82, 12, std::format("CPU   /   {} Hz", Fx::Hz), Muted);
        if (w > 390 && c.Button(w - 300, 7, 67, "+ Copy", false, !s.compare && s.tick < p.duration))
        {
            s.Apply(f, {"fx.emitter.copy.preview",
                        std::format(R"({{"emitter":"{}","startTick":{}}})", s.selected, s.tick)});
            return true;
        }
        if (c.Button(w - 223, 7, 68, "Bounds", s.bounds)) s.bounds = !s.bounds;
        if (c.Button(w - 151, 7, 68, "Overlap", s.overlap)) s.overlap = !s.overlap;
        if (c.Button(w - 79, 7, 69, "Original", s.compare))
        {
            s.Cancel();
            s.focus = {};
            s.compare = !s.compare;
            if (s.compare)
            {
                s.solo = 0;
                s.hidden.clear();
                s.Index();
            }
            return true;
        }
        if (f.event == SDK::Event::Down && f.y < top) return true;
        if (f.event == SDK::Event::DoubleClick && f.y >= top && f.y < transport)
        {
            s.Toggle();
            return true;
        }
        if (s.seek)
        {
            if (f.event == SDK::Event::Move || f.event == SDK::Event::Up)
            {
                s.Seek(tickAt());
                if (f.event == SDK::Event::Up) s.seek = false;
                return true;
            }
        }
        if (f.event == SDK::Event::Wheel && f.y >= rail && count < p.emitters.size())
        {
            const auto v = std::clamp(int(selected) + (f.delta < 0 ? 1 : -1), 0, int(p.emitters.size()) - 1);
            s.Select(p.emitters[v].id);
            return true;
        }
        const bool ready = s.clip.player && s.clip.tracks.size() == p.emitters.size();
        if (c.Paint() && ready)
        {
            const auto& data = s.clip.At(s.tick);
            s_preview.Show(f, top, transport - top, p, data, selected, s.Visibility(), s.overlap, s.bounds);
            const auto& e = p.emitters[selected];
            const auto& state = data.emitters[selected];
            const auto status =
                std::format("{}    {} / {} alive", e.name.substr(0, 16), state.particles.size(), e.capacity);
            c.Box(12, transport - 36, std::min(w - 24, 168.f + float(e.name.size()) * 6), 24, Well);
            c.Text(21, transport - 32, status);
            if (state.rejected && w > 470)
                c.Text(w - 132, transport - 32, std::format("{} rejected", state.rejected), Error);
            if (s.overlap || s.compare || !s.notice.empty())
            {
                c.Box(12, top + 10, std::min(w - 24, 243.f), 26, Well);
                c.Text(21, top + 15,
                       !s.notice.empty() ? s.notice
                       : s.overlap       ? "Brighter means more overlap"
                                         : "Original    /    read only",
                       s.notice.empty() ? Sea : Error);
            }
        }
        else if (!ready)
            c.Text(14, top + 22, s.notice, Error);

        c.Box(0, transport, w, 39, Base);
        auto jump = [&](float x, int direction, bool home) {
            const auto y = transport + 6;
            if (c.Over(x, y, 30, 26)) c.Box(x, y, 30, 26, Hot);
            const auto tip = x + 15 - direction * 3;
            c.Line(tip, y + 13, tip + direction * 6, y + 7, Ink);
            c.Line(tip, y + 13, tip + direction * 6, y + 19, Ink);
            if (home) c.Box(x + 8, y + 7, 1, 13, Ink);
            if (c.Press(x, y, 30, 26)) s.Seek(home ? 0 : int(s.tick) - direction);
        };
        jump(8, 1, true);
        jump(39, 1, false);
        jump(113, -1, false);
        c.Box(71, transport + 6, 39, 26, Copper);
        if (s.play)
        {
            c.Box(86, transport + 13, 3, 12, Well);
            c.Box(92, transport + 13, 3, 12, Well);
        }
        else
            for (int i = -6; i <= 6; ++i)
                c.Line(86, transport + 19 + i, 97 - std::abs(i) * 1.8f, transport + 19 + i, Well);
        if (c.Press(71, transport + 6, 39, 26)) s.Toggle();
        c.Text(157, transport + 11, std::format("{:.2f} s", s.tick / float(Fx::Hz)));
        if (w > 391) c.Text(219, transport + 11, std::format("{} / {}", s.tick, p.duration), Sea);
        if (w > 510 && count < p.emitters.size())
            c.Text(w - 211, transport + 11, std::format("{} / {}    Scroll", selected + 1, p.emitters.size()), Muted);
        if (c.Button(w - 66, transport + 6, 55, "Loop", s.loop)) s.loop = !s.loop;
        if (c.Press(0, transport, w, 39)) return true;

        c.Text(15, rail + 8, "Emitters", Muted);
        for (int i = 0; i <= 20; ++i)
        {
            const float x = left + span * float(i) / 20;
            c.Box(x, rail + 25, 1, 8, TrackColor);
            if (i % (w < 510 ? 10 : 5) == 0)
                c.Text(x - (i == 20 ? 24 : 0), rail + 4, std::format("{:.2g}s", duration * i / (20 * Fx::Hz)), Muted);
        }
        if (c.Press(left, rail, span + 6, 33))
        {
            s.seek = true;
            s.Seek(tickAt());
            return true;
        }

        for (std::size_t k = s.first; k < s.first + count; ++k)
        {
            const auto& e = p.emitters[k];
            const bool active = k == selected, show = s.Visible(e.id);
            auto color = Swatches[k % Swatches.size()];
            const float y = rail + 33 + (k - s.first) * row;
            c.Box(0, y, w, row - 1, active ? 0x282e2b : Plate);
            if (active) c.Box(0, y, 3, row - 1, color);
            c.Dot(15, y + 19, show ? color : TrackColor);
            c.Text(26, y + 11, e.name.substr(0, w > 520 ? 13 : 7), show ? Ink : Muted);
            if (c.Press(0, y, left - 50, row))
            {
                s.Select(e.id);
                return true;
            }
            const float eye = left - 38;
            c.Line(eye - 7, y + 19, eye, y + 14, Muted);
            c.Line(eye + 7, y + 19, eye, y + 14, Muted);
            c.Line(eye - 7, y + 19, eye, y + 24, Muted);
            c.Line(eye + 7, y + 19, eye, y + 24, Muted);
            if (show)
                c.Dot(eye, y + 19, Ink, 2);
            else
                c.Line(eye - 7, y + 13, eye + 7, y + 25, Copper);
            if (c.Press(left - 50, y, 24, row))
            {
                s.solo = 0;
                if (!s.hidden.erase(e.id)) s.hidden.insert(e.id);
                return true;
            }
            if (s.solo == e.id) c.Box(left - 24, y + 6, 21, 26, Rust);
            c.Text(left - 17, y + 11, "S", s.solo == e.id ? Copper : Muted);
            if (c.Press(left - 26, y, 25, row))
            {
                s.solo = s.solo == e.id ? 0 : e.id;
                return true;
            }
            const float x0 = xAt(e.startTick);
            if (e.endTick) c.Box(x0, y + 6, xAt(e.endTick) - x0, row - 13, Blend(Plate, color, .11f));
            for (int j = 0; j <= 4; ++j) c.Box(left + j * span / 4, y, 1, row - 1, Seam);
            if (c.Paint() && ready)
            {
                const auto& data = s.clip.tracks[k];
                const U32 samples = std::min(p.duration, 512u);
                for (U32 j = 0; j < samples; ++j)
                {
                    const U32 a = j * p.duration / samples, b = (j + 1) * p.duration / samples;
                    const float x = xAt(a), width = std::max(1.f, xAt(b) - x + .3f);
                    U32 maxLive = 0;
                    bool lost = false;
                    for (auto t = a + 1; t <= b; ++t)
                    {
                        maxLive = std::max(maxLive, data.alive[t]);
                        lost |= data.lost[t];
                    }
                    const float usage = 23.f * float(maxLive) / float(e.capacity);
                    c.Box(x, y + 31 - usage, width, usage, Blend(Plate, color, show ? .71f : .23f));
                    if (lost) c.Box(x, y + 5, width, 4, Error);
                }
            }
            if (e.endTick) c.Box(x0 - 1, y + 5, 3, row - 11, color);
            if (f.event == SDK::Event::RightClick && c.Over(left, y, span, row))
            {
                s.Select(e.id);
                s.mode = Mode::Budget;
                return true;
            }
            if (c.Press(left - 1, y, span + 3, row))
            {
                s.Select(e.id);
                if (e.endTick && !s.compare && std::abs(f.x - x0) < 6)
                    s.Begin({Field::Start, left, 0, span * e.endTick / duration, 0, float(e.endTick), 1});
                else
                {
                    s.seek = true;
                    s.Seek(tickAt());
                }
                return true;
            }
        }
        const float x = xAt(s.tick);
        c.Box(x, rail + 22, 1, h - rail - 22, Sea);
        c.Box(x - 4, rail + 18, 9, 6, Sea);
        return f.event == SDK::Event::Down || f.event == SDK::Event::Paint;
    }
} // namespace Flux

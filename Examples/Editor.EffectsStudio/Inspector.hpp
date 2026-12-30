#pragma once
#include "Canvas.hpp"
#include "Session.hpp"

namespace Flux
{
    inline bool Inspector(const SDK::Frame& f, Session& s)
    {
        Canvas c{f};
        const auto w = f.width, h = f.height;
        if (w < 213 || h < 342)
        {
            c.Text(12, 10, "Enlarge the stack", Muted);
            return false;
        }
        const float pad = 16, span = w - 2 * pad;
        auto& p = s.Display();
        auto i = s.Index();
        auto& e = p.emitters[i];
        auto& output = s.Output();
        auto& curve = s.Curve();
        auto& keys = curve.keys;
        if (s.keyIndex >= keys.size()) s.keyIndex = keys.size() - 1;
        const auto ink = Swatches[i % Swatches.size()];
        const bool editable = !s.compare;
        const bool paint = c.Paint();
        if (paint) s.controls.clear();
        c.Box(0, 0, w, h, Plate);
        c.Box(0, 0, w, 38, Base);
        constexpr const char* tabs[] = {"Stack", "Graph", "Budget"};
        for (int j = 0; j < 3; ++j)
        {
            const bool on = s.mode == Mode(j);
            const auto x = w * j / 3;
            if (c.Over(x, 0, w / 3, 38)) c.Box(x, 0, w / 3, 38, Hot);
            c.Text(x + w / 6 - 17, 11, tabs[j], on ? Ink : Muted);
            if (on) c.Box(x, 36, w / 3, 2, Copper);
            if (c.Press(x, 0, w / 3, 38))
            {
                s.Cancel();
                s.focus = {};
                s.mode = Mode(j);
                s.scroll = 0;
                return true;
            }
        }
        c.Dot(19, 60, ink);
        c.Text(31, 52, e.name.substr(0, w < 265 ? 10 : 16));
        const auto shape = std::array{"Sprite", "Streak", "Mesh", "Ribbon", "Volume"}[int(output.shape)];
        c.Text(w - 75, 52, std::format("{} {}", shape, s.output + 1), e.outputs.size() > 1 ? Sea : Muted);
        if (c.Press(w - 80, 38, 80, 40))
        {
            s.output = (s.output + 1) % e.outputs.size();
            s.keyIndex = 1;
            s.focus = {};
            return true;
        }
        c.Box(0, 80, w, 1, Seam);

        if (f.event == SDK::Event::Down || f.event == SDK::Event::Wheel || f.event == SDK::Event::DoubleClick ||
            f.event == SDK::Event::RightClick)
        {
            for (auto r : s.controls)
            {
                if (!editable || f.y < 82 || f.y >= h - 31 || !r.Inside(f) ||
                    (f.event == SDK::Event::Wheel && (f.modifiers & 2)))
                    continue;
                if (f.event == SDK::Event::RightClick)
                {
                    s.Cancel();
                    s.mode = r.field == Field::Capacity ? Mode::Budget : Mode::Graph;
                    return true;
                }
                if (r.height > 0)
                {
                    if (f.event == SDK::Event::DoubleClick)
                    {
                        s.mode = Mode::Graph;
                        return true;
                    }
                    const float u = (f.x - r.x) / r.width;
                    auto nearest = std::ranges::min_element(keys, {}, [&](Fx::Key k) { return std::abs(u - k.age); });
                    s.keyIndex = std::size_t(nearest - keys.begin());
                }
                if (f.event == SDK::Event::Wheel)
                {
                    const auto sign = f.delta > 0 ? 1.f : -1.f;
                    s.Set(f, r, s.Value(r.field) + r.step * sign * ((f.modifiers & 1) ? 10 : 1));
                }
                if (f.event == SDK::Event::Down)
                {
                    s.Begin(r);
                    s.Move(f);
                }
                return true;
            }
        }

        if (f.event == SDK::Event::Wheel)
        {
            s.scroll = std::clamp(s.scroll - (f.delta > 0 ? 60.f : -60.f), 0.f, s.maxScroll);
            return true;
        }
        float y = 91 - s.scroll;
        std::string tip;
        const auto title = [&](const std::string& text) {
            c.Text(pad, y, text);
            const float length = float(text.size()) * 6.5f + 14;
            c.Box(pad + length, y + 8, span - length, 1, Seam);
            y += 24;
        };
        auto slider = [&](Field field, const char* name, float lo, float hi, float step, const std::string& suffix,
                          const char* hint, float gap = 49.f) {
            const float value = s.Value(field);
            hi = std::max(hi, value);
            lo = std::min(lo, value);
            if (hi <= lo) return;
            Slider r{field, pad, y + 28, span, lo, hi, step};
            if (paint) s.controls.push_back(r);
            const bool focus = s.focus.field == field;
            const bool over = r.Inside(f) || c.Over(pad, y, span, 22);
            if (over) tip = hint;
            const float pos = span * std::clamp((value - lo) / (hi - lo), 0.f, 1.f);
            const auto text = focus && !s.entry.empty() ? s.entry + "|"
                                                        : (step >= 1     ? std::format("{:.0f}", value)
                                                           : step < .01f ? std::format("{:.3f}", value)
                                                                         : std::format("{:.2f}", value)) +
                                                              suffix;
            c.Text(pad, y, name, focus ? Sea : Ink);
            const float box = std::max(61.f, 10 + float(text.size()) * 6.9f);
            c.Box(w - pad - box, y - 2, box, 20, focus ? Hot : Well);
            c.Text(w - pad - box + 7, y, text, focus ? Sea : Copper);
            c.Box(pad, y + 27, span, 3, TrackColor);
            c.Box(pad, y + 27, pos, 3, editable ? Copper : Muted);
            c.Dot(pad + pos, y + 28, over ? Ink : editable ? Copper : Muted, 5);
            if (c.Press(w - pad - box, y - 2, box, 20) && editable)
            {
                s.Cancel();
                s.focus = r;
                tip = "Type a value and press Enter";
            }
            y += gap;
        };

        if (s.mode == Mode::Budget)
        {
            title("Particle pool");
            slider(Field::Capacity, "Capacity", 1, 1024, 1, " slots", "Reserved slots for this emitter");
            if (s.clip.player && i < s.clip.tracks.size())
            {
                const auto& row = s.clip.tracks[i];
                const auto& frame = s.clip.At(s.tick);
                const auto& stats = frame.emitters.at(i);
                const float fill = float(stats.particles.size()) / e.capacity;
                c.Box(pad, y + 2, span, 4, TrackColor);
                c.Box(pad, y + 2, span * fill, 4, Sea);
                y += 20;
                const auto stat = [&](const char* label, const std::string& value, U32 color = Ink) {
                    c.Text(pad, y, label, Muted);
                    c.Text(w - pad - 6.95f * float(value.size()), y, value, color);
                    y += 28;
                };
                stat("Alive", std::format("{} / {}", stats.particles.size(), e.capacity));
                stat("Requested", std::to_string(stats.requested));
                stat("Rejected", std::to_string(stats.rejected), stats.rejected ? Error : Ink);
                stat("Event loss", std::to_string(frame.rejectedEvents), frame.rejectedEvents ? Error : Ink);
                stat("Particle data", std::format("{:.1f} KiB", double(e.capacity) * sizeof(Fx::Particle) / 1024));
                y += 14;
                title(std::format("All {} ticks", p.duration));
                stat("Peak demand", std::format("{}{}", row.demand, row.exact ? "" : "+"));
                stat("Rejected", std::format("{} / {}", row.rejected, row.requested), row.rejected ? Error : Ink);
                if (c.Button(pad, y, 134, "Fit peak demand", true,
                             editable && row.exact && row.demand && row.demand != e.capacity))
                {
                    s.Set(f, {Field::Capacity, 0, 0, 1, 1, float(Fx::MaxCapacity), 1}, float(row.demand));
                    return true;
                }
                y += 43;
                c.Text(pad, y,
                       !row.exact     ? "Demand exceeds trial limits."
                       : row.rejected ? "Red marks show missed births."
                                      : "No births lost on this track.",
                       row.rejected ? Error : Sea);
                c.Text(pad, y + 25, "Fit covers this clip only.", Muted);
                c.Text(pad, y + 50, "Estimate covers one particle array.", Muted);
            }
            else
                c.Text(pad, y, "Clip exceeds preview limits.", Error);
        }
        else
        {
            const bool stack = s.mode == Mode::Stack;
            if (stack)
            {
                const float gap = std::clamp((h - 320) / 7, 40.f, 53.f);
                title(e.endTick ? "Spawn" : "On event");
                if (e.endTick)
                {
                    slider(Field::Rate, "Rate", 0, 500, 1, " / s", "Particles requested per second", gap);
                    slider(Field::Start, "Start tick", 0, float(e.endTick), 1, "", "First active interval", gap);
                }
                if (e.burst || !e.endTick)
                    slider(Field::Burst, "Burst", 0, 512, 1, "", "Requests per burst or event", gap);
                slider(Field::Life, "Lifetime", 1, 180, 1, " ticks", "60 ticks per second", gap);
                y += 6;
                title("Launch");
                slider(Field::Velocity, "Vertical speed", -12, 12, .1f, " m/s", "Upward speed before forces", gap);
                slider(Field::Spread, "Spread X", 0, 10, .1f, " m/s", "Horizontal launch variation", gap);
                if (s.Wind())
                    slider(Field::Wind, "Wind X   /   shared", -5, 5, .05f, " m/s", "Changes every bound drag module",
                           gap);
            }
            else
            {
                title("Output   /   opacity");
                float col = (span - 26) * .5f, right = pad + col + 26;
                auto node = [&](float x, float t, const std::string& name) {
                    c.Box(x, t, col, 31, 0x24312c);
                    c.Border(x, t, col, 31, TrackColor);
                    c.Text(x + 8, t + 7, name);
                };
                node(pad, y, "Age / life");
                node(right, y, std::format("Curve {}", curve.id));
                node(pad, y + 51, std::format("Gain {:.2f}", output.gain));
                node(right, y + 51, "Multiply");
                node(right, y + 102, "Opacity");
                for (auto v : {y + 15, y + 66})
                {
                    c.Line(pad + col, v, right, v, Sea);
                    c.Dot(pad + col, v, Sea, 3);
                    c.Dot(right, v, Sea, 3);
                }
                for (auto v : {y + 31, y + 82})
                {
                    c.Line(right + col / 2, v, right + col / 2, v + 20, Sea);
                    c.Dot(right + col / 2, v, Sea, 3);
                    c.Dot(right + col / 2, v + 20, Sea, 3);
                }
                if (editable && c.Press(right, y, col, 31))
                {
                    const auto n = std::size_t(&curve - p.curves.data());
                    const auto next = p.curves[(n + 1) % p.curves.size()].id;
                    if (curve.id != next)
                        s.Apply(f, {"fx.output.bind.preview",
                                    std::format(R"({{"emitter":"{}","output":"{}","curve":"{}"}})", e.id, output.id,
                                                next)});
                    return true;
                }
                if (c.Over(right, y, col, 31)) tip = "Select the next opacity curve";
                y += 150;
            }
            title(std::format("Opacity    /    curve {}", curve.id));
            slider(Field::Gain, "Gain", 0, 1, .01f, "", "Multiply opacity for this output", 43);
            const float chart = stack ? std::clamp(h - y - s.scroll - 111, 46.f, 100.f)
                                      : std::clamp(h - y - s.scroll - 228 - 30 * float(e.update.size()), 72.f, 160.f);
            Slider plot{Field::Key, pad, y, span, 0, 1, .001f, chart};
            if (paint) s.controls.push_back(plot);
            c.Box(pad, y, span, chart, Well);
            for (int j = 1; j < 5; ++j)
            {
                c.Box(pad + span * j / 5, y, 1, chart, Seam);
                c.Box(pad, y + chart * j / 5, span, 1, Seam);
            }
            const auto xKey = [&](const auto& k) { return pad + k.age * span; };
            const auto yKey = [&](const auto& k) { return y + chart * (1 - k.value); };
            for (std::size_t j = 1; j < keys.size(); ++j)
            {
                auto a = keys[j - 1], b = keys[j];
                const int parts = 1 + int((b.age - a.age) * std::min(span, 512.f));
                float sx = xKey(a), sy = yKey(a);
                for (int q = 1; q <= parts; ++q)
                {
                    const float t = float(q) / parts;
                    const float tx = std::lerp(xKey(a), xKey(b), t);
                    const float ty = std::lerp(yKey(a), yKey(b), t * t * (3 - 2 * t));
                    c.Line(tx, ty, tx, y + chart, 0x233d37);
                    c.Line(sx, sy, tx, ty, Sea);
                    sx = tx;
                    sy = ty;
                }
            }
            for (std::size_t j = 0; j < keys.size(); ++j)
            {
                const auto x = xKey(keys[j]), v = yKey(keys[j]);
                c.Dot(x, v, s.keyIndex == j ? Ink : Sea, 5);
                c.Dot(x, v, Well, 3);
            }
            if (plot.Inside(f)) tip = "Drag to edit age and opacity";
            y += chart + 13;
            if (s.keyIndex > 0 && s.keyIndex + 1 < keys.size())
                slider(Field::Key, "Key age", 0, 1, .01f, "", "Normalized time across lifetime");
            else
                c.Text(pad, y, "Endpoints have a fixed age", Muted);
            if (!stack)
            {
                y += 7;
                slider(Field::Size, "Diameter", .001f, 1.5f, .001f, " m", "Particle size in metres");
                slider(Field::Power, "Power", 0, 10, .1f, "", "Linear radiance multiplier");
                title("Update order");
                for (std::size_t j = 0; j < e.update.size(); ++j)
                {
                    auto m = e.update[j];
                    const char* name = std::array{"Gravity", "Drag", "Flutter", "Bounce"}[int(m.op)];
                    c.Text(pad, y + 5, std::format("{}    {}", j + 1, name), Muted);
                    if (c.Button(w - pad - 61, y, 61, "Earlier", false, editable && j > 0 && m.op != Fx::Op::Bounce))
                    {
                        s.Apply(f, {"fx.module.move.preview",
                                    std::format(R"({{"emitter":"{}","module":"{}","index":{}}})", e.id, m.id, j - 1)});
                        return true;
                    }
                    y += 30;
                }
            }
        }
        if (paint)
        {
            s.maxScroll = std::max(0.f, y + s.scroll - h + 33);
            if (s.scroll > 0)
            {
                c.Box(0, 0, w, 81, Base);
                for (int j = 0; j < 3; ++j)
                    c.Text(w * j / 3 + w / 6 - 17, 11, tabs[j], s.mode == Mode(j) ? Copper : Muted);
                c.Text(pad, 52, e.name.substr(0, 16));
                c.Text(w - 75, 52, shape, Muted);
            }
            s.scroll = std::min(s.scroll, s.maxScroll);
            if (s.maxScroll > 0) c.Box(w - 5, 82 + (h - 144) * s.scroll / s.maxScroll, 3, 28, Sea);
        }
        c.Box(0, h - 31, w, 31, Base);
        if (!s.notice.empty()) tip = s.notice;
        if (!s.entry.empty()) tip = "Enter applies     Esc cancels";
        if (s.compare) tip = "Original    /    read only";
        if (tip.empty()) tip = s.maxScroll > 0 ? "Ctrl + wheel to scroll" : "Wheel nudges     Shift x10";
        c.Text(pad, h - 24, tip, Muted);
        return f.event == SDK::Event::Down || f.event == SDK::Event::Paint;
    }
} // namespace Flux

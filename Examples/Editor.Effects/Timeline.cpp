#include "Effect.hpp"
#include "Studio.hpp"
#include <cmath>
#include <map>
#include <utility>
#include <vector>

namespace
{
    using namespace Embers;
    using namespace NGIN::Editor::SDK;

    constexpr U32 Ink = 0xe9ece8, Muted = 0x92a6af, Copper = 0xffaa62, Aqua = 0x73d9cf;
    constexpr U32 Night = 0x101822, Grid = 0x1d2b37, Track = 0x40525c;
    constexpr float Pad = 14;

    struct Canvas
    {
        const Frame& f;
        void Box(float x, float y, float w, float h, U32 color) const
        {
            if (w > 0 && h > 0) f.rect(f.canvas, x, y, w, h, color);
        }
        void Line(float x, float y, float u, float v, U32 color) const { f.line(f.canvas, x, y, u, v, color); }
        void Text(float x, float y, const std::string& text, U32 color = Ink) const
        {
            f.text(f.canvas, x, y, text.c_str(), color);
        }
        void Diamond(float x, float y, float r, U32 color) const
        {
            Line(x, y - r, x + r, y, color); Line(x + r, y, x, y + r, color);
            Line(x, y + r, x - r, y, color); Line(x - r, y, x, y - r, color);
        }
    };

    enum class Drag { None, Tick, Rate, Origin, Peak };
    struct Playhead
    {
        bool play{true};
        int tick{90};
        double start{-1}, last{};
        Drag drag{};
        Program before, draft;

        auto At(double now) const -> int
        {
            if (!play || now <= start) return tick;
            return (tick + int(std::fmod((now - start) * Hz, Duration))) % Duration;
        }

        void Toggle()
        {
            tick = At(last);
            play = !play;
            start = last;
        }

        // Changes exist only in this view until release. A host draft and
        // commit use exactly the same commands as the remote workflow.
        bool Apply(const Frame& f)
        {
            const auto operation = std::exchange(drag, Drag::None);
            if (draft == before || operation == Drag::Tick) return true;
            bool accepted = false;
            if (operation == Drag::Rate)
                accepted = f.Invoke("studio.effect.rate.preview",
                    std::format(R"({{"emitter":"9","particlesPerSecond":{}}})", draft.rate).c_str());
            if (operation == Drag::Peak)
                accepted = f.Invoke("studio.effect.peak.preview",
                    std::format(R"({{"emitter":"9","peak":{}}})", draft.peak).c_str());
            if (operation == Drag::Origin)
                accepted = f.Invoke("studio.effect.origin.preview",
                    std::format(R"({{"emitter":"9","x":{},"y":{}}})", draft.x, draft.y).c_str());
            if (accepted && !f.Invoke("document.commit")) f.Invoke("document.cancel");
            return true;
        }
    };
    std::map<std::string, Playhead> views;
    std::string focused;

    auto Transport(const Call& call, Writer out) noexcept -> bool
    try
    {
        const auto i = views.find(focused);
        if (i == views.end()) { out.Set("Open the ember timeline first"); return false; }
        auto& h = i->second;
        const std::string_view command = call.command;
        if (command == "reel.timeline.play") h.Toggle();
        else if (command == "reel.timeline.start") { h.tick = 0; h.start = h.last; }
        else
        {
            const auto arg = call.Arg("tick");
            const int tick = arg ? Reader::Number(arg) : -1;
            if (tick < 0 || tick > Duration) { out.Set("Expected a tick from 0 to 240"); return false; }
            h.tick = tick;
            h.play = false;
        }
        out.Set(std::format(R"({{"tick":{},"playing":{}}})", h.tick, h.play).c_str());
        return true;
    }
    catch (...) { out.Set("Invalid transport request"); return false; }

    float Glow(float age, int peak)
    {
        const float t = float(peak) * .01f;
        const float x = age < t ? age / t : (1 - age) / (1 - t);
        return x * x * (3 - 2 * x);
    }

    auto Mix(U32 a, U32 b, float weight) -> U32
    {
        U32 color{};
        for (auto shift : {0, 8, 16})
            color |= U32(std::lerp(float((a >> shift) & 255), float((b >> shift) & 255), weight)) << shift;
        return color;
    }

    struct Radiance
    {
        float r, g, b;
    };

    // A single scratch target is reused by paint callbacks. The host copies
    // the finished RGBA8 image before any other instance can use this buffer.
    struct Preview
    {
        std::vector<Radiance> background, energy;
        std::vector<unsigned char> pixels;
        int width{}, height{};
        float density{};

        void Resize(int w, int h, float units)
        {
            if (w == width && h == height && density == units) return;
            width = w;
            height = h;
            density = units;
            background.resize(w * h);
            pixels.resize(4 * w * h);
            const auto grid = [units](float x) {
                return std::max(0.f, 1 - std::abs(std::remainder(x, 32 * units)));
            };
            const float size = float(std::max(w, h));
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const float u = x - w * .5f, v = y - h * .5f;
                    const float vignette = std::max(0.f, 1 - 2 * (u*u + v*v) / (size * size));
                    const float light = .28f + .72f * vignette;
                    const float wire = std::max(grid(u), grid(v)) * light;
                    background[y*w + x] = {.0032f * light + .0042f * wire,
                                            .0065f * light + .0067f * wire,
                                            .0125f * light + .0090f * wire};
                }
        }

        // Integrate an emissive core and two wider scattering lobes along the
        // projected exposure segment. Tonemap once after additive accumulation.
        void Sprite(float x, float y, float vx, float vy, float radius, float glow, float age)
        {
            const float glare = radius * 9;
            const float inv = 1 / std::max(vx * vx + vy * vy, .001f);
            const float falloff = 1 / (radius * radius);
            const int a = std::max(0, int(x - std::max(vx, 0.f) - glare));
            const int b = std::min(width, int(x - std::min(vx, 0.f) + glare + 1));
            const int c = std::max(0, int(y - std::max(vy, 0.f) - glare));
            const int d = std::min(height, int(y - std::min(vy, 0.f) + glare + 1));
            const float heat = 1 - age;
            for (int j = c; j < d; ++j)
                for (int i = a; i < b; ++i)
                {
                    const float dx = x - i, dy = y - j;
                    const float t = std::clamp((dx * vx + dy * vy) * inv, 0.f, 1.f);
                    const float u = dx - t * vx, v = dy - t * vy;
                    const float r2 = (u*u + v*v) * falloff;
                    if (r2 >= 81) continue;
                    const float power = glow * (1 - .75f*t) * (1 - r2 / 81);
                    const float k = 1 / (1 + 1.8f * r2);
                    const float core = power * 5.f * k*k*k;
                    const float halo = power * (.21f * k + .013f / (1 + r2 * .12f));
                    auto& rgb = energy[j * width + i];
                    rgb.r += core + halo;
                    rgb.g += core * (.09f + heat * .50f) + halo * .115f;
                    rgb.b += core * (.006f + heat * .08f) + halo * .007f;
                }
        }

        bool Render(const Frame& f, float unit, const Program& p, const State& s)
        {
            if (!f.image) return false;
            constexpr float top = 36;
            const float h = f.height - 131, w = f.width;
            const float scale = std::min(1.35f, 768.f / std::max(w, h));
            Resize(std::max(1, int(w*scale)), std::max(1, int(h*scale)), unit * scale);
            energy = background;
            for (int i = 0; i < s.count; ++i)
            {
                const auto& item = s.sprites[i];
                const float age = float(item.age) / item.life;
                const float glow = Glow(age, p.peak) * (.86f + .14f * std::sin(.27f * (item.phase + item.age)));
                if (glow < .001f) continue;
                const float speed = p.wind + item.vx * (1 - age) + (24 - std::abs((item.phase + item.age) % 96 - 48));
                const float shutter = .054f * density;
                const auto radius = std::clamp(density * 1.47f, 1.35f, 4.f) * (.72f + .115f * (item.phase % 5));
                Sprite(width * .5f + item.x * density / Hz, height * .5f - item.y * density / Hz,
                       speed * shutter, -(item.vy - item.age / 9) * shutter, radius, glow, age);
            }
            const auto display = [](float light) {
                return static_cast<unsigned char>(255 * std::sqrt(light / (1 + light)) + .5f);
            };
            auto* dst = pixels.data();
            for (const auto& rgb : energy)
            {
                *dst++ = display(rgb.r);
                *dst++ = display(rgb.g);
                *dst++ = display(rgb.b);
                *dst++ = 255;
            }
            return f.image(f.canvas, 0, top, w, h, width, height, pixels.data());
        }
    };
    Preview image;

    struct Stage
    {
        float cx, cy, unit;
        explicit Stage(const Frame& f) : cx(f.width / 2), cy(36 + (f.height - 131) / 2),
            unit(std::min((f.width - 22) / (2 * ExtentX), (f.height - 142) / (2 * ExtentY))) {}
        float X(float x) const { return cx + unit * x; }
        float Y(float y) const { return cy - unit * y; }

        void DrawFallback(Canvas c, const Program& p, const State& s) const
        {
            c.Box(0, 36, c.f.width, c.f.height - 131, Night);
            for (int i = -4; i <= 4; ++i)
                c.Line(X(i * 32.f), Y(-ExtentY), X(i * 32.f), Y(ExtentY), Grid);
            for (int i = -3; i <= 3; ++i)
                c.Line(X(-ExtentX), Y(i * 32.f), X(ExtentX), Y(i * 32.f), Grid);

            // Opaque canvas marks in birth order. The preview approximates
            // a soft sprite with a warm halo and a short velocity streak.
            for (int i = 0; i < s.count; ++i)
            {
                const auto& item = s.sprites[i];
                const float age = float(item.age) / item.life;
                const float glow = Glow(age, p.peak);
                const float x = X(float(item.x) / Hz), y = Y(float(item.y) / Hz);
                const auto color = Mix(0xffe6a1, 0xf05120, age);
                const float radius = std::clamp(unit * 1.65f, .9f, 3.f) * (.5f + .7f * glow);
                const float tail = radius * 2;
                c.Line(x - tail * (item.vx + p.wind) / 60, y + tail * item.vy / 60,
                       x, y, Mix(Night, 0xfc5927, glow * .65f));
                c.Box(x - radius, y - radius, radius * 2, radius * 2, Mix(Night, color, glow));
            }
        }
        void Draw(Canvas c, const Program& p, const State& s) const
        {
            if (!image.Render(c.f, unit, p, s)) DrawFallback(c, p, s);
            const float ox = X(float(p.x)), oy = Y(float(p.y));
            c.Diamond(ox, oy, 8, Night);
            c.Diamond(ox, oy, 7, Aqua);
            c.Line(ox - 13, oy, ox - 5, oy, Aqua);
            c.Line(ox + 5, oy, ox + 13, oy, Aqua);
            c.Box(ox - 1, oy - 1, 2, 2, Ink);
        }
    };

    float Fraction(float x, float left, float span) { return std::clamp((x - left) / span, 0.f, 1.f); }

    auto Timeline(const Frame& f, Playhead& h, Program p) -> bool
    {
        const auto w = f.width, bottom = f.height;
        Canvas c{f};
        if (w < 184 || bottom < 195)
        {
            if (f.event == Event::Paint) c.Text(10, 10, "Enlarge timeline", Muted);
            h.drag = Drag::None;
            return true;
        }
        const Stage stage(f);
        const float rail = w - Pad * 2, timeY = bottom - 65, rateY = bottom - 23;
        const float rateX = 61, rateWidth = w - rateX - 72;
        if (f.event == Event::Down)
        {
            h.before = h.draft = p;
            if (f.y < 36)
            {
                if (f.x < 52) h.Toggle();
                else if (f.x < 99) h.tick = 0;
                else return false;
                h.start = f.seconds;
                return true;
            }
            if (f.y >= rateY - 17) h.drag = Drag::Rate;
            else if (f.y >= timeY - 26)
            {
                h.drag = Drag::Tick;
                h.play = false;
            }
            else if (std::hypot(f.x - stage.X(float(p.x)), f.y - stage.Y(float(p.y))) < 20) h.drag = Drag::Origin;
            else return false;
        }
        if (h.drag != Drag::None && h.before != p) h.drag = Drag::None;
        if (f.event != Event::Paint)
        {
            if (h.drag == Drag::None) return false;
            if (h.drag == Drag::Tick) h.tick = int(std::round(Fraction(f.x, Pad, rail) * Duration));
            else if (h.drag == Drag::Rate) h.draft.rate = int(std::round(120 * Fraction(f.x, rateX, rateWidth)));
            else if (h.drag == Drag::Origin)
            {
                h.draft.x = std::clamp(int(std::round((f.x - stage.cx) / stage.unit)), -ExtentX, ExtentX);
                h.draft.y = std::clamp(int(std::round((stage.cy - f.y) / stage.unit)), -ExtentY, ExtentY);
            }
            return f.event != Event::Up || h.Apply(f);
        }
        if (h.drag != Drag::None) p = h.draft;
        const int tick = h.At(f.seconds);
        const auto state = Replay(p, tick);
        c.Box(9, 6, 40, 24, Track);
        if (h.play) { c.Box(24, 12, 3, 12, Aqua); c.Box(31, 12, 3, 12, Aqua); }
        else for (int i = -6; i <= 6; ++i) c.Line(25, 18.f + i, 36.f - std::abs(i) * 1.8f, 18.f + i, Aqua);
        c.Text(59, 10, "Start", Muted);
        c.Text(110, 10, std::format("{:02d}.{:02d} s", tick / Hz, tick % Hz * 100 / Hz), Aqua);
        if (w >= 279) c.Text(w - 103, 10, std::format("{} / {}", state.count, Capacity), Muted);
        stage.Draw(c, p, state);
        if (state.dropped) c.Text(Pad, 43, std::format("{} dropped", state.dropped), Copper);
        for (int i = 0; i <= 40; ++i)
        {
            const float x = Pad + rail * i / 40;
            c.Line(x, timeY - (i % 10 == 0 ? 11 : 5), x, timeY, Track);
            if (i % 10 == 0) c.Text(x - 5, timeY + 3, std::to_string(i / 10), Muted);
        }
        const float now = Pad + rail * tick / Duration;
        c.Box(Pad, timeY, rail, 2, Track);
        c.Box(Pad, timeY, now - Pad, 2, Aqua);
        c.Box(now - 1, timeY - 17, 2, 20, Aqua);
        c.Box(now - 4, timeY - 18, 8, 4, Aqua);
        c.Text(Pad, rateY - 8, "Rate");
        c.Box(rateX, rateY, rateWidth, 3, Track);
        const float rate = rateWidth * p.rate / 120;
        c.Box(rateX, rateY, rate, 3, Copper);
        c.Box(rateX + rate - 2, rateY - 5, 4, 13, Ink);
        c.Text(w - 60, rateY - 8, std::format("{}/s", p.rate), Copper);
        return true;
    }

    auto Envelope(const Frame& f, Playhead& h, Program p) -> bool
    {
        const float span = f.width - Pad * 2, height = f.height - 84;
        if (span < 120 || height < 30) return false;
        if (f.event == Event::Down)
        {
            h.drag = Drag::Peak;
            h.draft = h.before = p;
        }
        if (h.drag == Drag::Peak && h.before != p) h.drag = Drag::None;
        if (f.event != Event::Paint)
        {
            if (h.drag != Drag::Peak) return false;
            h.draft.peak = std::clamp(int(std::round(Fraction(f.x, Pad, span) * 100)), 5, 95);
            return f.event != Event::Up || h.Apply(f);
        }
        if (h.drag == Drag::Peak) p = h.draft;
        Canvas c{f};
        c.Text(Pad, 11, std::format("Peak at {}%", p.peak));
        c.Box(Pad, 39, span, height, Night);
        for (int i = 1; i < 4; ++i)
        {
            const auto x = Pad + span * i / 4, y = 39 + height * i / 4;
            c.Line(x, 39, x, 39 + height, Grid);
            c.Line(Pad, y, Pad + span, y, Grid);
        }
        const auto y = [&](float t) { return 39 + height * (1 - Glow(t, p.peak)); };
        for (int i = 1; i <= 80; ++i)
            c.Line(Pad + span * (i - 1) / 80, y((i - 1) / 80.f), Pad + span * i / 80, y(i / 80.f), Copper);
        const auto peak = Pad + span * p.peak / 100;
        c.Line(peak, 39, peak, 39 + height, Copper);
        c.Diamond(peak, 39, 5, Ink);
        c.Text(Pad, height + 48, "Birth", Muted);
        c.Text(Pad + span - 39, height + 48, "End", Muted);
        return true;
    }

    template<bool Curve>
    auto Send(const Frame& f) noexcept -> bool
    try
    {
        const auto key = std::string(Curve ? "curve/" : "timeline/") + (f.instance ? f.instance : "");
        if (f.event == Event::Close) { views.erase(key); if (focused == key) focused.clear(); return true; }
        auto& h = views[key];
        h.last = f.seconds;
        if (!Curve && (focused.empty() || f.event == Event::Down || f.event == Event::Key)) focused = key;
        if (!Curve && f.event == Event::Key)
        {
            if (f.key == ' ') { h.Toggle(); return true; }
            if (f.key != 256 && f.key != 257) return false;
            const int step = f.modifiers & 1 ? 10 : 1;
            h.tick = std::clamp(h.At(f.seconds) + (f.key == 256 ? -step : step), 0, Duration);
            h.play = false;
            return true;
        }
        if (f.event == Event::Cancel) { h.drag = Drag::None; return true; }
        if (f.event != Event::Paint && f.event != Event::Down && f.event != Event::Move && f.event != Event::Up)
            return false;
        if (h.start < 0) h.start = f.seconds;
        const auto* raw = f.Read("studio.effect.program");
        if (!raw) return false;
        const auto p = Load(raw);
        return Curve ? Envelope(f, h, p) : Timeline(f, h, p);
    }
    catch (...) { return false; }

    constexpr const char* Dependencies[]{"studio"};
    constexpr Parameter Seek[]{{"tick", Value::Integer, "Target tick 0 through 240"}};
    constexpr Command Commands[]{
        {"reel.timeline.play", "Play or pause embers", Transport, Mode::Local, nullptr, 0, Studio::Type},
        {"reel.timeline.start", "Rewind embers", Transport, Mode::Local, nullptr, 0, Studio::Type},
        {"reel.timeline.seek", "Scrub to tick", Transport, Mode::Local, Seek, 1, Studio::Type}
    };
    constexpr View Views[]{
        {"reel.timeline", "Embers", Send<false>, Open | Continuous, Studio::Type},
        {"reel.curve", "Glow envelope", Send<true>, 0, Studio::Type}
    };
    constexpr Placement Places[]{
        {"edit/Effects", "reel.timeline.play", "Play / Pause"},
        {"edit/Effects", "reel.timeline.start", "Rewind"},
        {.surface = "edit/Effects", .command = "reel.timeline.seek", .label = "Go to 1 second", .arguments = R"({"tick":60})"},
        {"window/Effects", "reel.timeline.open", "Ember timeline"},
        {"window/Effects", "reel.curve.open", "Glow envelope"},
        {"context/panel", "reel.curve.open", "Glow envelope"}
    };
    constexpr Extension Reel{.id = "reel", .version = "1.0.0", .dependencies = Dependencies, .dependencyCount = 1,
                             .commands = Commands, .commandCount = std::size(Commands),
                             .views = Views, .viewCount = 2, .placements = Places, .placementCount = std::size(Places)};
}

NGIN_EDITOR_EXTENSION(Reel)

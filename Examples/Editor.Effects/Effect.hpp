#pragma once

// Header-only CPU playback. No editor, window or graphics dependency.
#include <algorithm>
#include <array>
#include <charconv>
#include <cstdint>
#include <format>
#include <stdexcept>
#include <string>
#include <string_view>

namespace Embers
{
    inline constexpr int Hz = 60, Duration = 240, Capacity = 192, ExtentX = 128, ExtentY = 96;
    inline constexpr std::size_t MaxBytes = 16 * 1024;
    struct Program
    {
        int seed{8407}, rate{30}, life{150}, wind{8}, lift{58}, spread{28}, x{}, y{-67}, peak{24};
        auto operator==(const Program&) const -> bool = default;

        void Check() const
        {
            if (seed <= 0) throw std::runtime_error("Expected a positive seed");
            if (rate < 0 || rate > 120) throw std::runtime_error("Rate must be 0 to 120 particles per second");
            if (life < 12 || life > Duration) throw std::runtime_error("Lifetime must be 12 to 240 ticks");
            if (wind < -60 || wind > 60) throw std::runtime_error("Wind must be -60 to 60");
            if (lift < 0 || lift > 120 || spread < 0 || spread > 60) throw std::runtime_error("Invalid launch velocity");
            if (x < -ExtentX || x > ExtentX || y < -ExtentY || y > ExtentY)
                throw std::runtime_error("Origin is outside the preview bounds");
            if (peak < 5 || peak > 95) throw std::runtime_error("Glow peak must be 5 to 95 percent of lifetime");
        }
    };

    // Strict small JSON subset for this format. The only strings are literal
    // ASCII vocabulary. Keys may be reordered. No unknown or duplicate keys.
    class Reader
    {
    public:
        explicit Reader(std::string_view text) : m_rest(text)
        {
            if (text.size() > MaxBytes) throw std::runtime_error("Effect file exceeds 16 KiB");
        }

        auto Read(bool cooked) -> Program
        {
            Program p;
            Expect('{');
            unsigned seen = 0;
            for (;;)
            {
                const auto key = String();
                Expect(':');
                const auto take = [&](unsigned bit) {
                    if (seen & bit) throw std::runtime_error("Duplicate effect field");
                    seen |= bit;
                };
                if (key == "version") { take(1); Equal(1); }
                else if (key == "seed") { take(2); p.seed = Integer(); }
                else if (key == (cooked ? "rate" : "particlesPerSecond")) { take(4); p.rate = Integer(); }
                else if (key == "lifeTicks") { take(8); p.life = Integer(); }
                else if (key == "wind") { take(16); p.wind = Integer(); }
                else if (key == "lift") { take(32); p.lift = Integer(); }
                else if (key == "spread") { take(64); p.spread = Integer(); }
                else if (key == "x") { take(128); p.x = Integer(); }
                else if (key == "y") { take(256); p.y = Integer(); }
                else if (key == "peak") { take(512); p.peak = Integer(); }
                else if (!cooked && key == "emitter") { take(1024); Word("9"); }
                else if (!cooked && key == "modules")
                {
                    take(2048);
                    Expect('['); Word("spawn"); Expect(','); Word("update"); Expect(','); Word("sprites"); Expect(']');
                }
                else if (cooked && key == "format") { take(1024); Word("studio.embers"); }
                else if (cooked && key == "stepHz") { take(2048); Equal(Hz); }
                else if (cooked && key == "capacity") { take(4096); Equal(Capacity); }
                else if (cooked && key == "overflow") { take(8192); Word("drop-new"); }
                else if (cooked && key == "halfExtent")
                {
                    take(16384);
                    Expect('['); Equal(ExtentX); Expect(','); Equal(ExtentY); Expect(']');
                }
                else throw std::runtime_error("Unexpected field in effect");
                if (Consume('}')) break;
                Expect(',');
            }
            if (seen != (cooked ? 32767u : 4095u)) throw std::runtime_error("Missing effect field");
            Space();
            if (!m_rest.empty()) throw std::runtime_error("Trailing data in effect");
            p.Check();
            return p;
        }

        static auto Number(std::string_view text) -> int
        {
            int n{};
            const auto end = text.data() + text.size();
            const auto parsed = std::from_chars(text.data(), end, n);
            if (parsed.ec != std::errc{} || parsed.ptr != end || (text.size() > 1 && text[0] == '0') ||
                (text.size() > 2 && text.starts_with("-0"))) throw std::runtime_error("Expected a decimal integer");
            return n;
        }

    private:
        std::string_view m_rest;
        void Space()
        {
            m_rest.remove_prefix(std::min(m_rest.find_first_not_of(" \n\r\t"), m_rest.size()));
        }
        bool Consume(char token)
        {
            Space();
            if (!m_rest.starts_with(token)) return false;
            m_rest.remove_prefix(1);
            return true;
        }
        void Expect(char token)
        {
            if (!Consume(token)) throw std::runtime_error("Malformed effect");
        }
        auto String() -> std::string_view
        {
            Expect('"');
            const auto end = m_rest.find('"');
            if (end == m_rest.npos) throw std::runtime_error("Unterminated effect field");
            const auto text = m_rest.substr(0, end);
            m_rest.remove_prefix(end + 1);
            return text;
        }
        auto Integer() -> int
        {
            Space();
            const auto token = m_rest.substr(0, m_rest.find_first_not_of("-0123456789"));
            const auto n = Number(token);
            m_rest.remove_prefix(token.size());
            return n;
        }
        void Equal(int expected)
        {
            if (Integer() != expected) throw std::runtime_error("Unsupported effect version or runtime limits");
        }
        void Word(std::string_view expected)
        {
            if (String() != expected) throw std::runtime_error("Unsupported effect format, emitter or module stack");
        }
    };

    struct Particle
    {
        // Integer subunits, 60 per world unit. Velocity in units per second.
        int x{}, y{}, vx{}, vy{}, age{}, life{}, phase{};
    };

    struct State
    {
        std::array<Particle, Capacity> sprites{};
        int tick{}, count{}, dropped{}, credit{};
        std::uint32_t random{};

        auto Next() -> unsigned
        {
            random ^= random << 13;
            random ^= random >> 17;
            random ^= random << 5;
            return random;
        }

        void Step(const Program& p)
        {
            credit += p.rate;
            while (credit >= Hz)
            {
                credit -= Hz;
                if (count == Capacity) { ++dropped; continue; }
                const int angle = int(Next() % 201) - 100;
                auto& s = sprites[count++];
                s.x = p.x * Hz + angle * 3;
                s.y = p.y * Hz;
                s.vx = p.spread * angle / 100;
                s.vy = p.lift * (70 + int(Next() % 61)) / 100;
                s.age = 0;
                s.life = p.life * (75 + int(Next() % 26)) / 100;
                s.phase = int(Next() % 96);
            }
            // Stable compaction preserves birth order for the sprite pass.
            int kept{};
            for (int i = 0; i < count; ++i)
            {
                auto s = sprites[i];
                if (++s.age > s.life) continue;
                const int flutter = 24 - std::abs((s.phase + s.age) % 96 - 48);
                s.x += p.wind + s.vx * (s.life - s.age) / s.life + flutter;
                s.y += s.vy - s.age / 9;
                if (std::abs(s.x) <= ExtentX * Hz && std::abs(s.y) <= ExtentY * Hz)
                    sprites[kept++] = s;
            }
            count = kept;
            ++tick;
        }

        [[nodiscard]] auto Snapshot() const -> std::string
        {
            std::uint64_t digest = 14695981039346656037ull;
            auto append = [&](std::uint32_t n) {
                for (int i = 0; i < 4; ++i) { digest ^= n & 255; digest *= 1099511628211ull; n >>= 8; }
            };
            append(tick); append(count); append(dropped); append(credit); append(random);
            for (int i = 0; i < count; ++i)
            {
                const auto& s = sprites[i];
                append(s.x); append(s.y); append(s.vx); append(s.vy); append(s.age); append(s.life); append(s.phase);
            }
            return std::format(R"({{"tick":{},"count":{},"dropped":{},"digest":"{:016x}"}})", tick, count, dropped, digest);
        }
    };

    [[nodiscard]] inline auto Replay(const Program& p, int tick) -> State
    {
        if (tick < 0 || tick > Duration) throw std::runtime_error("Expected tick 0 through 240");
        State s;
        s.random = p.seed;
        while (s.tick < tick) s.Step(p);
        return s;
    }

    [[nodiscard]] inline auto Load(std::string_view text) -> Program { return Reader(text).Read(true); }
}

#pragma once

#include "Canvas.hpp"
#include <NGIN/Effects/Runtime.hpp>
#include <NGIN/Editor/Extension.hpp>
#include <array>
#include <limits>

// The portable CPU preview uses the same streams and curves as playback.
// Backdrops are procedural staging aids. They never enter the cooked effect.
namespace Flux
{
    namespace SDK = NGIN::Editor::SDK;
    namespace Fx = NGIN::Effects;
    using Rgb = Fx::Vec3;
    using SDK::U32;

    inline float Clamp(float x)
    {
        return std::clamp(x, 0.f, 1.f);
    }
    inline Rgb Mix(Rgb a, Rgb b, float t)
    {
        return a + (b - a) * Clamp(t);
    }

    class Preview
    {
        enum class Stage
        {
            Bench,
            Falls,
            Ground
        };
        Stage m_stage{};
        int m_w{}, m_h{};
        float m_scale{}, m_y{};
        std::vector<Rgb> m_plate, m_canvas;
        std::vector<unsigned char> m_rgba;

        static float Noise(int x, int y)
        {
            U32 v = U32(x) * 0x7feb352du + U32(y) * 0x846ca68bu;
            v = (v ^ v >> 15) * 0xc2342435u;
            return float(v ^ v >> 16) / 4294967296.f;
        }

        static Rgb Metal(float u, float v, float grain)
        {
            const float floor = v + .031f * u;
            const float edge = std::abs(std::remainder(u + .13f, 1.21f));
            const float d = std::abs(u - .67f * v);
            Rgb color = Mix({.001f, .004f, .012f}, {.03f, .084f, .15f}, .27f / (.16f + .8f * d * d));
            color = color * (edge < .024f ? .37f : edge < .04f ? 1.35f : .45f + edge * .5f);
            if (floor < .46f)
            {
                const auto scratch = Noise(int(51 * floor), int(u * .8f)) * .016f;
                const auto k = 1.f / (1 + 8 * u * u + 3 * floor * floor);
                const auto g = 1.f / (1 + 1.7f * u * u + 26 * floor * floor);
                color = Rgb{.007f, .017f, .023f} + Rgb{.09f, .18f, .31f} * g + Rgb{.68f, .18f, .031f} * k;
                color = color * (floor < -.48f ? .34f : 1 + scratch * 12);
                if (std::abs(floor + .48f) < .02f) color = color * .25f;
                if (Noise(int(69 * u), int(69 * floor)) > .998f) color = color * .22f;
                if (std::abs(floor + .45f) < .008f) color = color * 1.42f;
                if (std::abs(floor + .025f) < .015f) color = color * .4f;
                if (std::abs(floor) < .02f && u < 0) color = color * (.6f + .26f * std::sin(u * 173 + floor * 70));
            }
            // Profile of the nozzle projected onto the weld seam.
            const float t = .64f * -u + .768f * v, x = .768f * u + .64f * v;
            const float r = t < .3f    ? .043f
                            : t < .59f ? .144f
                            : t < .89f ? .22f
                            : t < 1.f  ? .29f
                                       : .26f + .01f * std::sin(79 * t);
            if (t > .14f && std::abs(x) < r)
            {
                const float f = x / r, edgeLight = (f - .44f) * (f - .44f);
                const float l = .011f + .44f / (1 + edgeLight * 62) + .07f / (1 + 50 * (f + .88f) * (f + .88f));
                color = t < .55f ? Rgb{1, .32f, .11f} * (l + .17f) : Rgb{.66f, .84f, 1.08f} * l;
                if ((t > 1 && t < 1.6f) || (t > .61f && t < .84f))
                    color = color * (.42f + .39f * std::sin(117 * t + f * f * 1.6f));
                if (t > 1.65f) color = color * .35f;
                if (std::abs(t - 1.6f) < .024f) color = color * 1.65f;
                if (std::abs(t - .88f) < .02f || std::abs(t - .56f) < .017f) color = color * .17f;
            }
            return color * (.87f + .26f * grain);
        }

        static Rgb Cascade(float u, float v, float grain)
        {
            if (v < 0)
            {
                float ripple = Noise(int(u * 7 + v * 12), int(v * 60));
                return Mix({.007f, .037f, .047f}, {.18f, .39f, .42f},
                           (ripple * ripple + .2f) / (1 + .55f * u * u + v * v));
            }
            Rgb col = Mix({.57f, .72f, .75f}, {.17f, .36f, .51f}, (v - 4) * .5f);
            for (int layer = 0; layer < 3; ++layer)
            {
                const float p = u * 5 + 13 * layer;
                const float tree = Noise(int(std::floor(p)), layer);
                const float y = v - 4.45f + .31f * layer - .38f * std::sin(1.48f * u + 1.15f * layer);
                const float r = .64f * (.9f + tree * .38f);
                if (y < 0 ||
                    std::abs(std::remainder(p - .5f, 1.f)) < (r - y) * (.11f + .62f * tree + .14f * std::sin(y * 36)))
                    col = Mix({.13f, .23f, .25f}, {.012f, .056f, .062f}, layer * .49f);
            }
            const float colX = u * 1.19f + std::sin(v * .55f) * .2f;
            const int cliff = int(std::floor(colX));
            const float facet = colX - cliff;
            const auto variation = Noise(cliff, 27);
            float top = std::abs(u) < 1.6f ? 3.93f : 3.78f + .69f * variation;
            if (v < top + .066f * facet)
            {
                const float wet = .23f / (.5f + u * u);
                const float moss = Clamp((v - top + .29f) * 2.65f + grain * .4f);
                col = Mix({.045f, .062f, .063f}, {.125f, .177f, .114f}, moss);
                col = col *
                      ((.53f + variation * 1.47f - wet) * (facet < .65f ? .72f + facet * .37f : .62f - facet * .26f));
                if (v > top - .032f) col = col * 1.86f;
                col = col * (.92f + .32f * Noise(int(u * 89 + 1.8f * v), cliff));
            }
            return col * (.87f + grain * .24f);
        }

        void Prepare(int w, int h, Stage stage)
        {
            if (w == m_w && h == m_h && stage == m_stage) return;
            m_w = w;
            m_h = h;
            m_stage = stage;
            m_scale = std::min(w / (stage == Stage::Bench ? 5.2f : 8.f), h / (stage == Stage::Bench ? 2.95f : 5.9f));
            m_y = h * (stage == Stage::Bench ? .77f : .804f);
            if (stage == Stage::Falls) m_scale *= .89f;
            m_rgba.resize(w * h * 4);
            m_plate.resize(w * h);
            for (int y = 0; y < h; ++y)
                for (int x = 0; x < w; ++x)
                {
                    const auto u = (x - w * .5f) / m_scale, v = (m_y - y) / m_scale;
                    const float n = Noise(x, y), dx = float(x) / w - .5f, dy = float(y) / h - .5f;
                    auto c = stage == Stage::Bench ? Metal(u, v, n) : Cascade(u, v, n);
                    if (stage == Stage::Ground && v < 1.1f)
                        c = Mix({.032f, .037f, .024f}, {.12f, .135f, .047f},
                                n * .31f + .3f * std::sin(u * 4 + v * 3) + .2f * v);
                    m_plate[y * w + x] = c * (1 - 1.27f * (dx * dx + dy * dy));
                }
        }

        struct Stroke
        {
            float x, y, dx, dy, z, radius, alpha;
            Rgb power;
            Fx::Shape shape;
            bool selected;
        };
        std::vector<Stroke> m_strokes;

        void Draw(const Stroke& s, bool overlap)
        {
            const auto r = s.radius;
            const bool hot = s.shape == Fx::Shape::Streak;
            const float edge = r * (hot ? 6.f : 1.1f);
            const int x0 = int(std::max(0.f, s.x - std::max(s.dx, 0.f) - edge));
            const int x1 = int(std::min(float(m_w), s.x - std::min(s.dx, 0.f) + edge + 1));
            const int y0 = int(std::max(0.f, s.y - std::max(s.dy, 0.f) - edge));
            const int y1 = int(std::min(float(m_h), s.y - std::min(s.dy, 0.f) + edge + 1));
            const float inv = 1 / std::max(s.dx * s.dx + s.dy * s.dy, .001f);
            for (int y = y0; y < y1; ++y)
                for (int x = x0; x < x1; ++x)
                {
                    auto& c = m_canvas[y * m_w + x];
                    if (overlap)
                    {
                        c = c + Rgb{.0009f, .026f, .035f};
                        continue;
                    }
                    const float dx = s.x - x, dy = s.y - y, t = Clamp((dx * s.dx + dy * s.dy) * inv);
                    const float a = (dx - t * s.dx) / r, b = (dy - t * s.dy) / r;
                    const float d = a * a + b * b;
                    if (hot)
                    {
                        const float k = 1 / (1 + 2.34f * d);
                        c = c + s.power * (s.alpha * (1 - .55f * t) * (.12f * k + 1.1f * k * k * k));
                    }
                    else if (s.shape == Fx::Shape::Mesh)
                    {
                        if (std::abs(a) + .78f * std::abs(b) < 1)
                            c = Mix(c, s.power * (a < .16f ? .49f : .96f), s.alpha);
                    }
                    else if (d < 1)
                    {
                        const float light = s.shape == Fx::Shape::Volume   ? .31f
                                            : s.shape == Fx::Shape::Ribbon ? .56f
                                                                           : .89f;
                        c = Mix(c, s.power, light * (1 - d) * (1 - d) * s.alpha);
                    }
                }
        }

      public:
        void Show(const SDK::Frame& f, float top, float height, const Fx::Program& program, const Fx::Frame& frame,
                  std::size_t selected, const std::vector<bool>& visible, bool overlap, bool bounds)
        {
            const auto& e = program.emitters.front();
            const auto stage = e.origin.y >= 3.f                                                  ? Stage::Falls
                               : e.outputs.front().shape == Fx::Shape::Streak && e.origin.y < .3f ? Stage::Bench
                                                                                                  : Stage::Ground;
            const float factor = std::min(1.25f, 1024.f / std::max(height, f.width));
            Prepare(std::max(1, int(factor * f.width)), std::max(1, int(factor * height)), stage);
            if (overlap)
                m_canvas.assign(m_plate.size(), Rgb{.002f, .004f, .007f});
            else
                m_canvas = m_plate;
            m_strokes.clear();
            const auto w = float(m_w);
            std::uint64_t area{};
            float minX = w, maxX = 0, minY = m_h, maxY = 0;
            for (std::size_t i = 0; i < frame.emitters.size(); ++i)
            {
                if (!visible[i]) continue;
                for (const auto& p : frame.emitters[i].particles)
                    for (const auto& o : program.emitters[i].outputs)
                    {
                        const float alpha = Fx::Opacity(program, o, p);
                        if (alpha < .001f || !std::isfinite(alpha)) continue;
                        const float x = w * .5f + p.position.x * m_scale;
                        const float y = m_y - m_scale * (p.position.y - .19f * p.position.z);
                        if (!std::isfinite(x + y) || std::abs(x) + std::abs(y) > 1e6f) continue;
                        float dx = 0, dy = 0;
                        if (o.shape == Fx::Shape::Ribbon || o.shape == Fx::Shape::Streak)
                        {
                            const float time = o.shape == Fx::Shape::Ribbon ? .087f : .031f;
                            dx = p.velocity.x * m_scale * time;
                            dy = -(p.velocity.y - .19f * p.velocity.z) * m_scale * time;
                            if (!std::isfinite(dx + dy) || std::abs(dx) + std::abs(dy) > 1e6f) continue;
                        }
                        float r = std::clamp(o.size * m_scale * .5f, 1.15f, 80.f);
                        if (o.shape == Fx::Shape::Streak) r = std::min(2.f, r);
                        if (o.shape == Fx::Shape::Ribbon) r *= .45f + .35f * Noise(int(p.id), 1);
                        if (o.shape == Fx::Shape::Volume) r *= .45f + .55f * float(p.age) / p.life;
                        if (x + r < std::min(0.f, dx) || x - r > w + std::max(0.f, dx) || y + r < std::min(0.f, dy) ||
                            y - r > m_h + std::max(0.f, dy))
                            continue;
                        // Keep expensive edits reversible even with a full pool of large particles.
                        const float edge = r * (o.shape == Fx::Shape::Streak ? 6.f : 1.1f) * 2 + 2;
                        area += std::uint64_t(std::min(w, edge + std::abs(dx)) *
                                              std::min(float(m_h), edge + std::abs(dy)));
                        if (area > 24'000'000 || m_strokes.size() >= 65'536)
                        {
                            Canvas{f}.Text(14, top + 22, "CPU preview full. Reduce size or solo an emitter.", Error);
                            return;
                        }
                        m_strokes.push_back(
                            {x, y, dx, dy, p.position.z, r, alpha, o.color * o.power, o.shape, i == selected});
                        if (i == selected)
                        {
                            minX = std::min(minX, x - std::max(dx, 0.f) - r);
                            minY = std::min(minY, y - std::max(dy, 0.f) - r);
                            maxX = std::max(maxX, x - std::min(dx, 0.f) + r);
                            maxY = std::max(maxY, y - std::min(dy, 0.f) + r);
                        }
                    }
            }
            std::stable_sort(m_strokes.begin(), m_strokes.end(), [](auto& a, auto& b) { return a.z < b.z; });
            for (auto& s : m_strokes) Draw(s, overlap);
            if (stage == Stage::Bench && !overlap && visible.front() && !frame.emitters.front().particles.empty())
            {
                const auto glow =
                    std::min(1.f, frame.emitters.front().particles.size() * .032f) * e.outputs.front().gain;
                for (int y = 0; y < m_h; ++y)
                    for (int x = 0; x < m_w; ++x)
                    {
                        float a = (x - w * .5f) / m_scale, b = (y - m_y) / m_scale;
                        float d = a * a + b * b, f = glow * (.43f / (1 + 12 * d) + 43.f / (1 + 3100 * d) +
                                                             2.5f / (1 + 18 * a * a + 9750 * b * b));
                        const float core = 1070 * d;
                        f += glow * 35.f / (1 + core * core);
                        m_canvas[y * m_w + x] = m_canvas[y * m_w + x] + Rgb{f, .25f * f, .029f * f};
                    }
            }
            auto byte = [](float x) { return static_cast<unsigned char>(.5f + 255 * std::sqrt(x / (1 + x))); };
            auto* p = m_rgba.data();
            for (auto c : m_canvas)
            {
                *p++ = byte(c.x);
                *p++ = byte(c.y);
                *p++ = byte(c.z);
                *p++ = 255;
            }
            const float sx = f.width / w, sy = height / m_h;
            if (!f.image || !f.image(f.canvas, 0, top, f.width, height, m_w, m_h, m_rgba.data()))
            {
                f.rect(f.canvas, 0, top, f.width, height, 0x0d1520);
                for (auto& s : m_strokes)
                    if (s.x >= 0 && s.x < w && s.y >= 0 && s.y + 2 < m_h)
                        f.rect(f.canvas, s.x * sx, top + s.y * sy, 2, 2, s.selected ? 0xffc97e : 0x93d8d0);
            }
            if (bounds && maxX > minX && maxY > minY)
            {
                const float l = std::max(0.f, minX * sx), r = std::min(f.width - 1, maxX * sx);
                const float t = top + std::max(0.f, minY * sy), b = top + std::min(height - 1, maxY * sy);
                for (float x = l; x < r; x += 9)
                    for (float y : {t, b}) f.line(f.canvas, x, y, std::min(x + 5, r), y, 0x8dded5);
                for (float y = t; y < b; y += 9)
                    for (float x : {l, r}) f.line(f.canvas, x, y, x, std::min(y + 5, b), 0x8dded5);
            }
        }
    };
} // namespace Flux

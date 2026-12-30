#pragma once
#include <NGIN/Editor/Extension.hpp>
#include <algorithm>
#include <array>
#include <string>

namespace Flux
{
    namespace SDK = NGIN::Editor::SDK;
    using SDK::U32;
    constexpr U32 Ink = 0xe5e8e3, Muted = 0xa7b4af, Copper = 0xffb36a, Sea = 0x86d8ce, Error = 0xff8a71;
    constexpr U32 Plate = 0x1b201e, Base = 0x151917, Well = 0x101513, Seam = 0x343b37, TrackColor = 0x49534f;
    constexpr U32 Hot = 0x39413d, Rust = 0x503a2a;
    constexpr std::array<U32, 6> Swatches{Copper, 0xec946f, 0x93bdca, 0x8cc6a1, 0x98aade, 0xe5c585};
    inline U32 Blend(U32 a, U32 b, float t)
    {
        U32 value = 0;
        for (auto k : {0, 8, 16}) value |= U32(((a >> k) & 255) * (1 - t) + ((b >> k) & 255) * t) << k;
        return value;
    }
    struct Canvas
    {
        const SDK::Frame& f;
        bool Paint() const { return f.event == SDK::Event::Paint; }
        bool Over(float x, float y, float w, float h) const
        {
            return f.x >= x && f.y >= y && f.x < x + w && f.y < y + h;
        }
        bool Press(float x, float y, float w, float h) const { return f.event == SDK::Event::Down && Over(x, y, w, h); }
        void Box(float x, float y, float w, float h, U32 color) const
        {
            if (Paint() && w > 0 && h > 0) f.rect(f.canvas, x, y, w, h, color);
        }
        void Border(float x, float y, float w, float h, U32 color) const
        {
            Box(x, y, w, 1, color);
            Box(x, y + h - 1, w, 1, color);
            Box(x, y, 1, h, color);
            Box(x + w - 1, y, 1, h, color);
        }
        void Line(float x, float y, float u, float v, U32 color) const
        {
            if (Paint()) f.line(f.canvas, x, y, u, v, color);
        }
        void Text(float x, float y, const std::string& str, U32 color = Ink) const
        {
            if (Paint()) f.text(f.canvas, x, y, str.c_str(), color);
        }
        void Dot(float x, float y, U32 color, float r = 4) const
        {
            Box(x - r + 1, y - r, r * 2 - 2, r * 2, color);
            Box(x - r, y - r + 1, r * 2, r * 2 - 2, color);
        }
        bool Button(float x, float y, float w, const std::string& label, bool on = false, bool enabled = true) const
        {
            const bool hot = enabled && Over(x, y, w, 26);
            Box(x, y, w, 26, hot ? Hot : on ? Rust : Base);
            Text(x + std::max(5.f, (w - float(label.size()) * 6.6f) * .5f), y + 5, label,
                 !enabled ? TrackColor
                 : on     ? Copper
                 : hot    ? Ink
                          : Muted);
            return enabled && Press(x, y, w, 26);
        }
    };
} // namespace Flux

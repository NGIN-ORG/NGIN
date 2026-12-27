#pragma once

#include <NGIN/Primitives.hpp>

namespace NGIN::Platform
{
    // Logical keys for action bindings. Text entry requires a separate IME path.
    enum class Key : UInt8
    {
        Unbound,
        A, B, C, D, E, F, G, H, I, J, K, L, M,
        N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
        Digit0, Digit1, Digit2, Digit3, Digit4, Digit5, Digit6, Digit7, Digit8, Digit9,
        Escape, Tab, Space, Shift, Enter, Delete, Left, Right, Up, Down,
        MouseLeft, MouseRight, MouseMiddle,
        Control, Alt, F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12
    };
    static_assert(static_cast<UInt8>(Key::F12) < 64);

    // Copy an input frame into a replay or synthesize one without a native window.
    // Press and release can both be true for a tap between consecutive polls.
    struct InputFrame
    {
        bool quit = false;
        bool focused = false;
        UInt32 width = 0, height = 0;
        F32 mouseX = 0, mouseY = 0; // Client pixels from the top left.
        F32 deltaX = 0, deltaY = 0, wheel = 0; // Positive wheel moves up.
        F32 dragX = 0, dragY = 0; // Motion while the primary button was held.

        [[nodiscard]] constexpr auto Down(Key key) const noexcept -> bool { return (m_held & Bit(key)) != 0; }
        [[nodiscard]] constexpr auto Pressed(Key key) const noexcept -> bool { return (m_pressed & Bit(key)) != 0; }
        [[nodiscard]] constexpr auto Released(Key key) const noexcept -> bool { return (m_released & Bit(key)) != 0; }

        constexpr void Set(Key key, bool down) noexcept
        {
            const auto bit = Bit(key);
            if (down)
            {
                m_pressed |= bit & ~m_held;
                m_held |= bit;
            }
            else
            {
                m_released |= bit & m_held;
                m_held &= ~bit;
            }
        }

        constexpr void MoveTo(F32 x, F32 y) noexcept
        {
            if (m_tracking)
            {
                deltaX += x - mouseX;
                deltaY += y - mouseY;
                if (Down(Key::MouseLeft))
                {
                    dragX += x - mouseX;
                    dragY += y - mouseY;
                }
            }
            m_tracking = true;
            mouseX = x;
            mouseY = y;
        }

        constexpr void BeginFrame() noexcept
        {
            m_pressed = m_released = 0;
            deltaX = deltaY = dragX = dragY = wheel = 0;
        }

        constexpr void LoseFocus() noexcept
        {
            focused = false;
            m_tracking = false;
            m_released |= m_held;
            m_held = m_pressed = 0;
            deltaX = deltaY = dragX = dragY = wheel = 0;
        }

    private:
        [[nodiscard]] static constexpr auto Bit(Key key) noexcept -> UInt64
        {
            const auto index = static_cast<UInt8>(key);
            return index && index < 64 ? UInt64{1} << index : 0;
        }

        UInt64 m_held = 0, m_pressed = 0, m_released = 0;
        bool m_tracking = false;
    };

    // An action can be bound to two controls. Either press triggers it once per poll.
    struct Binding
    {
        Key primary = Key::Unbound;
        Key alternate = Key::Unbound;

        [[nodiscard]] constexpr auto Down(const InputFrame& frame) const noexcept -> bool
        {
            return frame.Down(primary) || frame.Down(alternate);
        }

        [[nodiscard]] constexpr auto Pressed(const InputFrame& frame) const noexcept -> bool
        {
            return frame.Pressed(primary) || frame.Pressed(alternate);
        }
    };
}

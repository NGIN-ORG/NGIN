#pragma once

#include <NGIN/Primitives.hpp>
#include <bitset>
#include <span>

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
        Control, Alt, F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12,
        Backspace, Minus, Period, Comma, Count
    };

    // Copy an input frame into a replay or synthesize one without a native window.
    // Press and release can both be true for a tap between consecutive polls.
    struct InputFrame
    {
        bool quit = false;
        bool focused = false;
        bool captureLost = false; // Held mouse buttons were cancelled by the window system.
        UInt32 width = 0, height = 0;
        F32 mouseX = 0, mouseY = 0; // Client pixels from the top left.
        F32 deltaX = 0, deltaY = 0, wheel = 0; // Positive wheel moves up.
        F32 dragX = 0, dragY = 0; // Motion while the primary button was held.

        [[nodiscard]] constexpr auto Down(Key key) const noexcept -> bool { return m_held[Index(key)]; }
        [[nodiscard]] constexpr auto Pressed(Key key) const noexcept -> bool { return m_pressed[Index(key)]; }
        [[nodiscard]] constexpr auto Released(Key key) const noexcept -> bool { return m_released[Index(key)]; }

        // Ordered down transitions, including multiple taps of the same key.
        [[nodiscard]] constexpr auto Presses() const noexcept -> std::span<const Key> { return {m_keys, m_count}; }
        [[nodiscard]] constexpr auto PressesOverflowed() const noexcept -> bool { return m_overflow; }

        [[nodiscard]] constexpr auto TextInput() const noexcept -> std::span<const char32_t>
        {
            return {m_text, m_characters};
        }

        constexpr void Type(char32_t value) noexcept
        {
            if (value < 32 || value == 127 || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) return;
            if (m_characters == std::size(m_text)) m_overflow = true;
            else m_text[m_characters++] = value;
        }

        constexpr void Set(Key key, bool down) noexcept
        {
            const auto i = Index(key);
            if (!i || m_held[i] == down) return;
            m_held[i] = down;
            if (down)
            {
                m_pressed[i] = true;
                if (m_count < std::size(m_keys)) m_keys[m_count++] = key;
                else m_overflow = true;
            }
            else m_released[i] = true;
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
            captureLost = false;
            m_characters = 0;
            m_count = 0;
            m_overflow = false;
            m_pressed.reset();
            m_released.reset();
            deltaX = deltaY = dragX = dragY = wheel = 0;
        }

        constexpr void LoseCapture() noexcept
        {
            captureLost |= Down(Key::MouseLeft) || Down(Key::MouseMiddle) || Down(Key::MouseRight);
            Set(Key::MouseLeft, false);
            Set(Key::MouseRight, false);
            Set(Key::MouseMiddle, false);
        }

        constexpr void LoseFocus() noexcept
        {
            LoseCapture();
            m_characters = 0;
            focused = false;
            m_tracking = false;
            m_released |= m_held;
            m_count = 0;
            m_overflow = false;
            m_held.reset();
            m_pressed.reset();
            deltaX = deltaY = dragX = dragY = wheel = 0;
        }

    private:
        [[nodiscard]] static constexpr auto Index(Key key) noexcept -> UIntSize
        {
            return key < Key::Count ? static_cast<UIntSize>(key) : 0;
        }

        std::bitset<static_cast<UIntSize>(Key::Count)> m_held{}, m_pressed{}, m_released{};
        Key m_keys[32]{};
        char32_t m_text[32]{};
        UInt8 m_characters{};
        UInt8 m_count{};
        bool m_overflow{};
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

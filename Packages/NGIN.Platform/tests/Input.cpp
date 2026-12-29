#include <NGIN/Platform/Input.hpp>

#include <stdexcept>

using namespace NGIN::Platform;

namespace
{
    constexpr auto Replay() -> bool
    {
        InputFrame frame;
        frame.focused = true;
        frame.width = 1200;
        frame.Set(Key::W, true);
        frame.Set(Key::MouseRight, true);
        frame.Set(Key::F12, true);
        frame.Set(Key::F12, false);
        frame.wheel = 1;
        frame.MoveTo(406, 200);
        frame.MoveTo(300, 180);
        frame.Set(Key::MouseLeft, true);
        frame.MoveTo(304, 195);
        frame.Set(Key::MouseLeft, false);
        frame.MoveTo(404, 200);
        if (frame.deltaX != -2 || frame.deltaY || frame.dragX != 4 || frame.dragY != 15)
            return false;
        const auto snapshot = frame;
        frame.BeginFrame();
        frame.Set(Key::W, true);
        Binding forward{Key::Up, Key::W};
        if (!forward.Pressed(snapshot) || !forward.Down(frame) || forward.Pressed(frame) ||
            !snapshot.Pressed(Key::F12) || !snapshot.Released(Key::F12) || snapshot.Down(Key::F12) ||
            frame.Released(Key::F12) || frame.deltaX || frame.dragX || frame.wheel || frame.mouseX != 404)
            return false;
        forward.alternate = Key::Z;
        if (forward.Down(frame) || forward.Pressed(snapshot))
            return false;
        frame.Set(Key::Z, true);
        if (!forward.Pressed(frame))
            return false;
        frame.LoseFocus();
        frame.MoveTo(50, 100);
        frame.Set(Key::Unbound, true);
        frame.Set(static_cast<Key>(255), true);
        return !frame.focused && !frame.deltaX && !frame.deltaY && !forward.Down(frame) && !forward.Pressed(frame) &&
               frame.Released(Key::W) && frame.Released(Key::MouseRight) && frame.width == 1200 &&
               !Binding{}.Down(frame) && !frame.Down(static_cast<Key>(255)) && snapshot.Down(Key::W);
    }
    static_assert(Replay());

    constexpr auto OrderedKeys() -> bool
    {
        InputFrame frame;
        for (auto key : {Key::Minus, Key::Digit1, Key::Period, Key::Digit1, Key::Backspace})
        {
            frame.Set(key, true);
            frame.Set(key, true);
            frame.Set(key, false);
        }
        const auto taps = frame.Presses();
        if (taps.size() != 5 || taps[0] != Key::Minus || taps[2] != Key::Period ||
            taps[3] != Key::Digit1 || !frame.Released(Key::Backspace)) return false;
        frame.BeginFrame();
        if (!frame.Presses().empty()) return false;
        for (int i = 0; i < 40; ++i)
        {
            frame.Set(Key::Digit0, true);
            frame.Set(Key::Digit0, false);
        }
        if (!frame.PressesOverflowed() || !frame.Pressed(Key::Digit0)) return false;
        frame.LoseFocus();
        return frame.Presses().empty() && !frame.PressesOverflowed();
    }
    static_assert(OrderedKeys());

    constexpr auto Capture() -> bool
    {
        InputFrame input;
        input.focused = true;
        input.Set(Key::MouseRight, true);
        input.Set(Key::MouseRight, false);
        input.LoseCapture(); // Normal release also triggers WM_CAPTURECHANGED.
        if (input.captureLost) return false;
        input.BeginFrame();
        input.Set(Key::MouseRight, true);
        input.Set(Key::MouseLeft, true);
        input.LoseCapture();
        if (!input.focused || !input.captureLost || !input.Released(Key::MouseRight) ||
            !input.Released(Key::MouseLeft)) return false;
        input.BeginFrame();
        return !input.captureLost && !input.Down(Key::MouseRight);
    }
    static_assert(Capture());

    constexpr auto Characters() -> bool
    {
        InputFrame input;
        input.Type(U'ö');
        input.Type(0xd800);
        input.Type(0x110000);
        input.Type(U'界');
        if (input.TextInput().size() != 2 || input.TextInput()[1] != U'界') return false;
        input.BeginFrame();
        if (!input.TextInput().empty()) return false;
        for (int i = 0; i < 33; ++i) input.Type(U'a');
        if (!input.PressesOverflowed()) return false;
        input.LoseFocus();
        return input.TextInput().empty() && !input.PressesOverflowed();
    }
    static_assert(Characters());
}

int main()
{
    if (!Replay())
        throw std::runtime_error("Input replay diverged");
}

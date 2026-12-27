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
}

int main()
{
    if (!Replay())
        throw std::runtime_error("Input replay diverged");
}

# NGIN.Platform

Create a native window and sample keyboard and pointer input on Windows
(Win32) or Linux (X11 or XWayland via XCB). The default `Platform` library
has no graphics dependency. Select only the `Input` library for headless
action evaluation and replay. Both use NGIN.Base Foundation.

```xml
<Uses>
  <Package Name="NGIN.Platform" Version="0.1" />
</Uses>
```

For CMake consumers the targets are `NGIN::Platform` and
`NGIN::Platform::Input`. See [Engine.Forest](../../Examples/Engine.Forest/)
for the native handle conversion and swapchain lifecycle.

```cpp
#include <NGIN/Platform/Window.hpp>

int main()
{
    using namespace NGIN::Platform;
    Window window(1280, 720, "Input");
    Binding exit{Key::Escape, Key::Enter};
    for (;;)
    {
        const auto frame = window.Poll();
        if (frame.quit || exit.Pressed(frame))
            break;
        // Update the world and pace the frame here.
    }
}
```

## Window ownership

Create, poll and destroy each window on its owning thread. Poll all windows.
Win32 dispatches messages for the thread, and each window consumes its own
input transitions when polled. XCB uses a private connection per window.
Pass a null-terminated UTF-8 string to the constructor or `SetTitle`. Invalid
dimensions or a null title throw `std::invalid_argument`. Window system
failures throw `std::runtime_error`.
On Win32, the requested client area can exceed the virtual desktop for
high-resolution rendering tests. Use the extent from `Poll()` when
creating presentation resources.

Call `Window::UseMonitorScale()` before opening windows on the host thread
for per-monitor DPI on Windows. `Bounds()` returns the client origin in
desktop pixels, drawable extent and UI scale. `Place()` restores a client
rectangle, constraining it to an available work area on Windows or the
X screen on Linux. X11 position requests are advisory to the window manager.
The host can change pointer feedback with `SetCursorShape()`.

`Native()` borrows the platform handles. On Win32, `window` contains an HWND.
On Linux, `display` is the XCB connection and `window` is its XID. A close
request sets `quit` until destruction or an explicit `Window::CancelClose()`
on a live window, for example to confirm unsaved edits. Release the swapchain before destroying
the window. Skip presentation when the client width or height is zero, and
recreate the swapchain when the drawable extent changes.

## Input and replay

- Include `<NGIN/Platform/Input.hpp>` for standalone `InputFrame` and
  `Binding`. A binding accepts a primary and optional alternate key. Reassign
  either field to remap the action. The default `Key::Unbound` never fires.
- `Down` is the end-of-poll state. `Pressed` and `Released` record transitions,
  so a quick tap can produce both in one frame. Keyboard auto-repeat leaves
  the key held. Losing focus cancels pending presses and releases held controls.
- `captureLost` distinguishes a cancelled pointer gesture from a normal
  button release. Win32 sets it when another window takes capture with a
  button still down. `LoseCapture()` releases the mouse buttons without
  changing keyboard focus. `BeginFrame()` clears the flag.
- `Presses()` borrows the first 32 down transitions in order, including
  repeated taps. Check `PressesOverflowed()` before accepting a numeric edit.
  Backspace, minus, period and comma are logical keys. This API has no IME.
- `TextInput()` returns up to 32 Unicode scalars from Win32 character
  messages or the basic X11 keyboard map. `Type()` supplies test input.
  Overflow shares the `PressesOverflowed()` flag.
- `mouseX` and `mouseY` are client pixels from the top left. `deltaX` and
  `deltaY` accumulate motion since the last poll. Use `dragX` and `dragY`
  for primary-button drags, even when the button was released before polling.
  Positive wheel motion means scrolling up.
- Copy frames with their simulation ticks and binding settings for in-memory
  replay. Consume edges and deltas once, then call `BeginFrame()` on the copy
  before additional fixed steps. Construct test frames using `Set`, `MoveTo`
  and `LoseFocus`. The struct layout is private to the build. Persistent
  replays should store versioned logical actions.
- This initial input surface covers action keys and pointer buttons. Text
  composition, gamepads and relative pointer locking remain future work.

## Tests

Run from the repository root with a C++23 toolchain. On Linux install XCB
and X11 keysym headers. Enable the window check on a desktop. It sends
synthetic messages only to its own window.

```sh
cmake -S Packages/NGIN.Platform -B build/platform-forest -G Ninja -DCMAKE_BUILD_TYPE=Release -DNGIN_PLATFORM_WINDOW_TESTS=ON
cmake --build build/platform-forest
ctest --test-dir build/platform-forest --output-on-failure
```

Use `-DNGIN_PLATFORM_WINDOW_TESTS=OFF` for the headless input test alone.

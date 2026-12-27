#include <NGIN/Platform/Window.hpp>

#include <chrono>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#    include <windows.h>
#else
#    include <X11/keysym.h>
#    include <xcb/xcb.h>

#    include <cstdlib>
#    include <cstring>
#endif

namespace
{
    void Check(bool success, const char* message)
    {
        if (!success)
            throw std::runtime_error(message);
    }

#ifndef _WIN32
    // Send only to the window owned by this test, then synchronize with the
    // server before polling. No global pointer or keyboard input is generated.
    struct Events
    {
        xcb_connection_t* connection;
        xcb_window_t window;

        void Send(const auto& event) const
        {
            static_assert(sizeof(event) <= 32);
            char packet[32]{};
            std::memcpy(packet, &event, sizeof(event));
            const auto sent = xcb_send_event_checked(connection, false, window, XCB_EVENT_MASK_NO_EVENT, packet);
            auto* error = xcb_request_check(connection, sent);
            const bool success = !error;
            std::free(error);
            Check(success, "Cannot send X11 event");
        }

        void Press(xcb_keysym_t symbol, bool coreRepeat = true, bool release = true) const
        {
            const auto* setup = xcb_get_setup(connection);
            const auto first = setup->min_keycode;
            const auto count = static_cast<std::uint8_t>(setup->max_keycode - first + 1);
            const auto request = xcb_get_keyboard_mapping(connection, first, count);
            const auto reply = std::unique_ptr<xcb_get_keyboard_mapping_reply_t, decltype(&std::free)>{
                xcb_get_keyboard_mapping_reply(connection, request, nullptr), &std::free};
            Check(reply != nullptr, "Cannot read X11 keyboard map");
            const auto* symbols = xcb_get_keyboard_mapping_keysyms(reply.get());
            xcb_key_press_event_t key{};
            for (int i = 0; i < count; ++i)
                if (symbols[i * reply->keysyms_per_keycode] == symbol)
                    key.detail = static_cast<xcb_keycode_t>(first + i);
            Check(key.detail != 0, "Shortcut missing from X11 keyboard map");
            key.event = window;
            key.time = 10;
            key.response_type = XCB_KEY_PRESS;
            Send(key);
            key.time = 12;
            // Core repeat emits a release and press at the same time.
            if (coreRepeat)
            {
                key.response_type = XCB_KEY_RELEASE;
                Send(key);
            }
            key.response_type = XCB_KEY_PRESS;
            Send(key);
            if (!release) return;
            key.response_type = XCB_KEY_RELEASE;
            key.time = 13;
            Send(key);
        }

        auto Atom(const char* name) const -> xcb_atom_t
        {
            const auto request = xcb_intern_atom(connection, true, static_cast<std::uint16_t>(std::strlen(name)), name);
            auto* reply = xcb_intern_atom_reply(connection, request, nullptr);
            Check(reply != nullptr, "Cannot read X11 window protocol atom");
            const auto atom = reply->atom;
            std::free(reply);
            Check(atom != XCB_NONE, "Window did not register its close protocol");
            return atom;
        }
    };
#endif
}

int main()
try
{
    using namespace std::chrono_literals;
    using NGIN::Platform::Key;
    NGIN::Platform::Window::UseMonitorScale();
    NGIN::Platform::Window window(320, 240, "NGIN.Platform");
    try
    {
        NGIN::Platform::Window invalid(0, 0);
        throw std::runtime_error("Zero client size accepted");
    }
    catch (const std::invalid_argument&) {}

    window.SetTitle("NGIN.Platform | Input check");
    auto state = window.Poll();
    for (int i = 0; i < 200 && !state.width; ++i)
    {
        std::this_thread::sleep_for(10ms);
        state = window.Poll();
    }
    Check(state.width && state.height && !state.quit,
          "Window did not open with the expected initial state");
    const auto native = window.Native();
#ifdef _WIN32
    const auto handle = reinterpret_cast<HWND>(native.window);
    const auto press = [handle](WPARAM key) {
        SendMessageW(handle, WM_KEYDOWN, key, 1);
        SendMessageW(handle, WM_KEYDOWN, key, (1L << 30) | 1);
        SendMessageW(handle, WM_KEYUP, key, 1);
    };
    SendMessageW(handle, WM_KILLFOCUS, 0, 0);
    SendMessageW(handle, WM_SETFOCUS, 0, 0);
    press(VK_SPACE);
    press('H');
    press('T');
    press(VK_OEM_MINUS);
    press(VK_OEM_PERIOD);
    press(VK_BACK);
    SendMessageW(handle, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 20));
    SendMessageW(handle, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(20, 10));
    SendMessageW(handle, WM_LBUTTONUP, 0, MAKELPARAM(20, 10));
    SendMessageW(handle, WM_MOUSEWHEEL, MAKEWPARAM(0, WHEEL_DELTA), 0);
#else
    const Events events{static_cast<xcb_connection_t*>(native.display), static_cast<xcb_window_t>(native.window)};
    xcb_focus_in_event_t focus{};
    focus.event = events.window;
    focus.response_type = XCB_FOCUS_OUT;
    events.Send(focus);
    focus.response_type = XCB_FOCUS_IN;
    events.Send(focus);
    events.Press(XK_space);
    events.Press(XK_h, false);
    events.Press(XK_t);
    events.Press(XK_minus);
    events.Press(XK_period);
    events.Press(XK_BackSpace);
    xcb_button_press_event_t button{};
    button.event = events.window;
    button.response_type = XCB_BUTTON_PRESS;
    button.detail = XCB_BUTTON_INDEX_1;
    button.event_x = 10;
    button.event_y = 20;
    events.Send(button);
    xcb_motion_notify_event_t motion{};
    motion.event = events.window;
    motion.response_type = XCB_MOTION_NOTIFY;
    motion.event_x = 20;
    motion.event_y = 10;
    events.Send(motion);
    button.response_type = XCB_BUTTON_RELEASE;
    button.event_x = 20;
    button.event_y = 10;
    events.Send(button);
    button.response_type = XCB_BUTTON_PRESS;
    button.detail = XCB_BUTTON_INDEX_4;
    events.Send(button);
#endif
    state = window.Poll();
    Check(state.focused && state.Pressed(Key::Space) && state.Released(Key::Space) &&
          state.Pressed(Key::H) && state.Pressed(Key::T), "Key transitions missing");
    Check(state.Pressed(Key::Minus) && state.Pressed(Key::Period) && state.Pressed(Key::Backspace),
          "Numeric editing keys missing");
    Check(state.dragX == 10 && state.dragY == -10 && state.wheel == 1 &&
          state.Pressed(Key::MouseLeft) && state.Released(Key::MouseLeft), "Incorrect drag or zoom");
    state = window.Poll();
    Check(!state.deltaX && !state.deltaY && !state.wheel && !state.Pressed(Key::H) && !state.Released(Key::T),
          "Poll did not consume edges and motion");

#ifdef _WIN32
    SendMessageW(handle, WM_KEYDOWN, 'W', 1);
    Check(window.Poll().Down(Key::W), "Held key missing");
    SendMessageW(handle, WM_KEYDOWN, 'W', (1L << 30) | 1);
    state = window.Poll();
    Check(!state.Pressed(Key::W) && state.Down(Key::W), "Auto-repeat pressed key twice");
    SendMessageW(handle, WM_SIZE, SIZE_MINIMIZED, 0);
#else
    events.Press(XK_w, false, false);
    Check(window.Poll().Down(Key::W), "Held key missing");
    events.Press(XK_w, true, false);
    state = window.Poll();
    Check(!state.Pressed(Key::W) && !state.Released(Key::W) && state.Down(Key::W), "X11 repeat changed held state");
    xcb_unmap_notify_event_t hide{};
    hide.response_type = XCB_UNMAP_NOTIFY;
    hide.window = events.window;
    events.Send(hide);
#endif
    state = window.Poll();
    Check(!state.width && !state.height, "Minimized window still has a drawable extent");
    Check(!state.focused && state.Released(Key::W) && !state.Down(Key::W), "Focus loss left a key held");
#ifdef _WIN32
    SendMessageW(handle, WM_SIZE, SIZE_RESTORED, MAKELPARAM(640, 360));
#else
    xcb_configure_notify_event_t resize{};
    resize.response_type = XCB_CONFIGURE_NOTIFY;
    resize.window = events.window;
    resize.width = 640;
    resize.height = 360;
    events.Send(resize);
    xcb_map_notify_event_t show{};
    show.response_type = XCB_MAP_NOTIFY;
    show.window = events.window;
    events.Send(show);
#endif
    state = window.Poll();
    Check(state.width == 640 && state.height == 360, "Window did not resume at the new extent");
#ifdef _WIN32
    SendMessageW(handle, WM_CLOSE, 0, 0);
    Check(IsWindow(handle), "WM_CLOSE invalidated the window before swapchain retirement");
#else
    xcb_client_message_event_t close{};
    close.response_type = XCB_CLIENT_MESSAGE;
    close.format = 32;
    close.window = events.window;
    close.type = events.Atom("WM_PROTOCOLS");
    close.data.data32[0] = events.Atom("WM_DELETE_WINDOW");
    events.Send(close);
#endif
    Check(window.Poll().quit && window.Poll().quit, "Close request was lost");
    window.CancelClose();
    Check(!window.Poll().quit, "Close request was not canceled");
    {
        NGIN::Platform::Window floating(300, 240, "NGIN.Platform | Inspector");
        floating.Place({-100000, -100000, 360, 260});
        floating.SetCursorShape(NGIN::Platform::Cursor::ResizeHorizontal);
        for (int i = 0; i < 100; ++i)
        {
            std::this_thread::sleep_for(10ms);
            if (floating.Poll().width == 360) break;
        }
        const auto bounds = floating.Bounds();
        Check(bounds.width && bounds.height && bounds.x > -100000 && bounds.y > -100000 && bounds.scale >= 1,
              "Offscreen window could not be recovered");
#ifdef _WIN32
        const auto second = reinterpret_cast<HWND>(floating.Native().window);
        SendMessageW(second, WM_CHAR, 0xd83c, 0);
        SendMessageW(second, WM_CHAR, 0xdf32, 0);
        SendMessageW(second, WM_CLOSE, 0, 0);
        const auto event = floating.Poll();
        Check(event.quit && event.TextInput().size() == 1 && event.TextInput().front() == 0x1f332,
              "Detached text or close lost");
#endif
    }
    Check(!window.Poll().quit, "Closing a detached window quit another window");
#ifdef _WIN32
    NGIN::Platform::Window large(3840, 2160, "NGIN.Platform | Large client area");
    const auto extent = large.Poll();
    Check(extent.width == 3840 && extent.height == 2160, "Win32 clamped the requested client area");
#endif
    return 0;
}
catch (const std::exception& error)
{
    std::cerr << error.what() << '\n';
    return 1;
}
